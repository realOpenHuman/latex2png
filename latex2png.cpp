#include <png.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <charconv>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace fs = std::filesystem;
using std::string;
using std::runtime_error;

namespace {
constexpr unsigned scale = 4;

struct TempDir {
    char path[32] = "/tmp/latex2png-XXXXXX";
    TempDir() {
        if (!mkdtemp(path)) throw std::system_error(errno, std::generic_category(), "mkdtemp");
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

// Keep the renderer logs out of the PNG stream.
void run(const TempDir& dir, std::vector<string> args) {
    std::vector<char*> argv;
    for (auto& arg : args) argv.push_back(arg.data());
    argv.push_back(nullptr);
    const pid_t pid = fork();
    if (pid < 0) throw std::system_error(errno, std::generic_category(), "fork");
    if (pid == 0) {
        if (dup2(STDERR_FILENO, STDOUT_FILENO) < 0 || chdir(dir.path) ||
            setenv("openin_any", "p", 1) || setenv("openout_any", "p", 1)) {
            perror("latex2png");
            _exit(126);
        }
        execvp(argv[0], argv.data());
        perror(argv[0]);
        _exit(127);
    }
    int status;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) throw std::system_error(errno, std::generic_category(), "waitpid");
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0)
        throw runtime_error(args.front() + " failed");
}

string document(const string& source) {
    const auto start = source.find_first_not_of(" \t\r\n");
    if (start == string::npos) throw runtime_error("empty LaTeX input");
    if (source.find("\\documentclass") != string::npos) return source;
    const bool delimited = source[start] == '$' || source.compare(start, 2, "\\[") == 0 ||
                           source.compare(start, 2, "\\(") == 0;
    return string(R"(\documentclass{article}
\usepackage{amsmath,amssymb}
\pagestyle{empty}
\begin{document}
)") + (delimited ? source : "\\[\n" + source + "\n\\]") + "\n\\end{document}\n";
}

struct Image {
    png_image data{};
    Image() { data.version = PNG_IMAGE_VERSION; }
    ~Image() { png_image_free(&data); }
};

void writeGray4(unsigned width, unsigned height, unsigned dpi, const png_byte* pixels) {
    auto png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!png) throw runtime_error("cannot create PNG writer");
    auto info = png_create_info_struct(png);
    if (!info) {
        png_destroy_write_struct(&png, nullptr);
        throw runtime_error("cannot create PNG header");
    }
    if (setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        throw runtime_error("cannot write grayscale PNG");
    }
    png_init_io(png, stdout);
    png_set_IHDR(png, info, width, height, 4, PNG_COLOR_TYPE_GRAY, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    const unsigned ppm = (dpi * 10000 + 127) / 254;
    png_set_pHYs(png, info, ppm, ppm, PNG_RESOLUTION_METER);
    png_write_info(png, info);
    const size_t stride = (width + 1) / 2;
    for (unsigned y = 0; y < height; ++y) png_write_row(png, pixels + y * stride);
    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    if (std::fflush(stdout)) throw std::system_error(errno, std::generic_category(), "stdout");
}

void convert(const fs::path& raster, unsigned dpi) {
    Image input;
    auto& src = input.data;
    if (!png_image_begin_read_from_file(&src, raster.c_str()))
        throw runtime_error("cannot read rendered page: " + string(src.message));
    if (std::uint64_t(src.width) * src.height > 100000000)
        throw runtime_error("rendered page too large; reduce DPI");
    src.format = PNG_FORMAT_RGB;
    std::vector<png_byte> rgb(PNG_IMAGE_SIZE(src));
    const png_color white{255, 255, 255};
    if (!png_image_finish_read(&src, &white, rgb.data(), 0, nullptr))
        throw runtime_error(src.message);

    const unsigned width = (src.width + scale - 1) / scale;
    const unsigned height = (src.height + scale - 1) / scale;
    const size_t stride = (width + 1) / 2;
    std::vector<png_byte> pixels(stride * height);
    constexpr unsigned denom = 1000 * scale * scale * 17;
    for (unsigned y = 0; y < height; ++y) {
        for (unsigned x = 0; x < width; ++x) {
            // Average ink coverage before quantizing. Outside the tight crop is white.
            unsigned ink = 0;
            for (unsigned j = y * scale; j < (y + 1) * scale && j < src.height; ++j) {
                for (unsigned i = x * scale; i < (x + 1) * scale && i < src.width; ++i) {
                    const auto* p = &rgb[3 * (size_t(j) * src.width + i)];
                    ink += 255000 - (299 * p[0] + 587 * p[1] + 114 * p[2]);
                }
            }
            const unsigned gray = 15 - (ink + denom / 2) / denom;
            // Each row starts in the high nibble, even for odd widths.
            pixels[y * stride + x / 2] |= gray << (x % 2 ? 0 : 4);
        }
    }
    writeGray4(width, height, dpi, pixels.data());
}
} // namespace

int main(int argc, char** argv) try {
    if ((argc != 3 && argc != 4) || string(argv[1]) != "-d")
        throw runtime_error("usage: latex2png -d DPI [LATEX] > output.png (trusted input only)");
    const string value = argv[2];
    const auto end = value.data() + value.size();
    unsigned dpi = 0;
    auto parsed = std::from_chars(value.data(), end, dpi);
    if (parsed.ec != std::errc{} || parsed.ptr != end || dpi < 36 || dpi > 1200)
        throw runtime_error("DPI must be an integer between 36 and 1200");
    string source;
    if (argc == 4) source = argv[3];
    else source.assign(std::istreambuf_iterator<char>(std::cin), {});
    TempDir dir;
    std::ofstream tex(fs::path(dir.path) / "input.tex");
    tex.exceptions(std::ios::badbit | std::ios::failbit);
    tex << document(source);
    tex.close();
    run(dir, {"latex", "-no-shell-escape", "-interaction=nonstopmode", "-halt-on-error", "input.tex"});
    run(dir, {"dvipng", "--nogs", "-q", "-T", "tight", "-D", std::to_string(dpi * scale),
              "-bg", "White", "-fg", "Black", "-l", "1", "-o", "page.png", "input.dvi"});
    convert(fs::path(dir.path) / "page.png", dpi);
    return 0;
} catch (const std::exception& e) {
    std::cerr << "latex2png: " << e.what() << '\n';
    return 1;
}
