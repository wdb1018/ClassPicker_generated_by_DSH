# 编译说明（Windows 10 / 11 x64）

## 1. 环境要求

- Windows 10 x64 或更高版本
- **Visual Studio 2022**，安装「使用 C++ 的桌面开发」工作负载（MSVC v143、Windows 10/11 SDK）
- **CMake 3.20+**
- 无需 vcpkg，SDL3、SDL3_ttf、SDL3_image 及运行库已放入 `third_party/`
- 不要用 MinGW 编译：随包的 `.lib` 是 MSVC 导入库，发布 DLL 也是 MSVC 构建版本

已验证的版本：Visual Studio 2022 17.14、CMake 4.1、Windows SDK 10.0.26100、SDL3 3.4.12。

## 2. 构建发布版 GUI

在项目根目录执行：

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
.\bin\ClassPicker.exe
```

生成的文件在 `bin\`：

```text
ClassPicker.exe
SDL3.dll
SDL3_ttf.dll
SDL3_image.dll
libpng16-16.dll, libwebp*.dll, libavif-16.dll, aom.dll, dav1d.dll, tiff.dll
VCRUNTIME140.dll
assets\
licenses\
README.md
```

CMake 的 post-build 步骤会自动复制这些 DLL 和资源。可直接把 `bin\` 作为便携版目录。

### 关键构建选项

| 选项 | 默认 | 说明 |
| --- | --- | --- |
| `CLASSPICKER_CONSOLE` | OFF | 生成带控制台的调试版本，能看到 SDL 日志 |
| `CLASSPICKER_BUILD_TESTS` | OFF | 构建 `tests/` 中的核心逻辑测试 |

调试版本：

```powershell
cmake -S . -B build-console -G "Visual Studio 17 2022" -A x64 -DCLASSPICKER_CONSOLE=ON
cmake --build build-console --config Release --parallel
```

CMake 已配置：

- 静态 MSVC 运行库（`/MT`），`ClassPicker.exe` 不依赖 VC++ Redistributable；
- 嵌入 `assets/ClassPicker.manifest`，声明 Windows 10 支持、Per-Monitor-V2 DPI 感知和长路径支持；
- `_WIN32_WINNT=0x0A00`，面向 Windows 10 API；
- 语言标准 C++20，UTF-8 源文件。

## 3. 运行核心逻辑测试

```powershell
cmake -S . -B build-tests -G "Visual Studio 17 2022" -A x64 -DCLASSPICKER_BUILD_TESTS=ON
cmake --build build-tests --config Release --target ClassPickerTests
ctest --test-dir build-tests -C Release --output-on-failure
```

测试覆盖：轮次上限、全员抽完、关闭轮次、启用 / 停用、持久化、公式解析、文本编码、分隔符。

集成自检（实际跑三种抽取路径，输出到 stderr，不污染正式配置）：

```powershell
.\bin\ClassPicker.exe --offscreen --data .\selftest-data --draw-selftest
```

## 4. 打包便携版

项目附带 `package.ps1`：

```powershell
powershell -ExecutionPolicy Bypass -File .\package.ps1
```

它会：

1. 以 Release 构建 GUI；
2. 创建 `dist\ClassPicker\`；
3. 只复制运行所需的 exe、DLL、assets、licenses、README、BUILDING、NOTICE；
4. 生成 `dist\ClassPicker-v1.2.0-win64.zip`。

## 5. 依赖替换 / 升级

依赖目录：

```text
third_party/
  SDL3/
    include/SDL3/
    lib/x64/SDL3.lib
    bin/SDL3.dll
  SDL3_ttf/
    include/SDL3_ttf/
    lib/x64/SDL3_ttf.lib
    bin/SDL3_ttf.dll
  SDL3_image/
    include/SDL3_image/
    lib/SDL3_image.lib
    bin/*.dll
  runtime/x64/VCRUNTIME140.dll
  licenses/
```

更换 SDL 版本时，需要同时替换头文件、x64 导入库和 DLL。请使用 **Release** 版本 DLL；Debug 版 SDL DLL 会依赖 `VCRUNTIME140D.dll` 与 `ucrtbased.dll`，不能在干净的 Windows 10 上运行。

替换图片 DLL 后，建议至少验证 PNG 和 JPG 壁纸都能加载。

## 6. 常见问题

**Q：启动时提示找不到字体？**  
程序优先使用 `assets/fonts/` 中可选的 `NotoSansSC-Regular.otf` / `ui-regular.ttf`，否则使用 Windows 系统的微软雅黑（`msyh.ttc`）、等线或黑体。Windows 10 中文系统一般无需额外配置。

**Q：数据保存在哪里？**  
默认为程序旁 `data\config.json`。如果程序目录不可写，则使用 `%APPDATA%\ClassPicker\ClassPicker\`。程序内「设置 → 关于」或「抽取规则」可以打开实际数据目录。

**Q：为什么窗口不是满屏？可以拖动缩放吗？**  
窗口尺寸固定，不能拖动边缘缩放。请到「设置 → 窗口」选择固定分辨率；程序会根据 800 单位设计高度和窗口宽高比扩展横向画布。超过屏幕的预设会显示为「超出屏幕」，自动适配会在预设都放不下时生成一个能完整容纳的 16:10 尺寸。

**Q：16:9 和 16:10 的界面有什么不同？**  
设计高度始终为 800；16:9 窗口会得到更宽的逻辑画布（约 1422×800），左/中/右三栏和设置页会利用额外宽度，不拉伸文字。16:10 使用 1280×800 的经典布局。

**Q：可以直接用 MinGW 编译吗？**  
不建议。项目使用 MSVC 导入库和预编译 SDL DLL，MSVC 2022 是已验证的构建方式。
