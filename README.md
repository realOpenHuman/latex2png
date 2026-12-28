# latex2png

将 LaTeX 公式渲染为抗锯齿的 4 位灰度 PNG（16 级灰度）。

安装 C++17 编译器、Make、libpng 开发包、LaTeX 和 dvipng 后，在项目目录运行：

```bash
make
./latex2png -d 300 '\frac{a}{b}' > formula.png
```

`-d` 指定分辨率（36～1200 DPI），`>` 将图片保存到文件。仅处理可信的 LaTeX 输入。
