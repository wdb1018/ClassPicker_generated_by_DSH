# 第三方组件与许可证声明

ClassPicker 自身源码使用 MIT License（见 `LICENSE`）。发布包同时包含以下第三方组件，它们分别遵循自己的许可证。

## SDL3

- 项目：https://github.com/libsdl-org/SDL
- 版本：3.4.12（发布包中 `SDL3.dll` / `SDL3.lib` 为 Release 版本）
- 许可证：zlib License
- 许可证全文：`licenses/SDL3/SDL3/LICENSE.txt`

## SDL3_ttf

- 项目：https://github.com/libsdl-org/SDL_ttf
- 版本：3.1.0
- 许可证：zlib License
- 许可证全文：`licenses/SDL3_ttf/LICENSE.txt`

## SDL3_image 及可选图片编解码库

- 项目：https://github.com/libsdl-org/SDL_image
- 许可证与可选的 libpng、libwebp、libavif、aom、dav1d、TIFF 等组件说明：
  - `licenses/SDL3_image/LICENSE.txt`
  - `licenses/SDL3_image/optional/*`
- 随包 DLL：`SDL3_image.dll`、`libpng16-16.dll`、`libwebp*.dll`、`libavif-16.dll`、`aom.dll`、`dav1d.dll`、`tiff.dll`。

## Microsoft Visual C++ Runtime

- 文件：`VCRUNTIME140.dll`（x64）
- 来源：Microsoft Visual Studio 2022 可再发行组件
- 用途：`SDL3_image.dll` 及图片编解码 DLL 所需。
- 该文件按 Microsoft Visual Studio 的可再发行条款随本程序一同分发。它不是 ClassPicker 源码的一部分。
- 官方可再发行组件说明：https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist

## 字体

程序不随包分发字体文件，运行时优先读取：

- `assets/fonts/NotoSansSC-Regular.otf`、`ui-regular.ttf`（如果用户自行放置）；
- Windows 系统字体：微软雅黑（`msyh.ttc`）、等线（`Deng.ttf`）、黑体（`simhei.ttf`）、Segoe UI。

系统字体的版权和许可由微软 / 字体权利人所有，本程序只调用系统已安装字体。

## 平台与工具链

- Windows 10 SDK / Visual Studio 2022：用于构建，不分发其工具。
- CMake：仅用于构建。

## 说明

本文件不是法律意见。如果你要再分发本程序，请同时保留 `licenses/` 中的原始许可证文本，并根据你的分发方式确认各组件的最新许可要求。
