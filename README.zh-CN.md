<h1><img src="docs/images/logo/kompou-banner.svg" width="100%" alt="Kompou"></h1>

[English](README.md) | [日本語](README.ja.md) | **简体中文**

Kompou 用一个 TypeScript 文件构建产品的安装包：Windows 的 `.msi`，macOS 的 `.pkg` 和 `.dmg`。它是一个命令行工具，另带可选的桌面应用 `kompou-gui`，可在 Windows、macOS 和 Linux 上运行。Linux 的 `.deb` 和 `.rpm` 是[实验性功能](docs/linux.md)，发布版的 Kompou 不能构建它们。

## 快速开始

**1. 安装 Kompou。** 脚本把它安装到你的用户文件夹，不需要管理员权限、sudo 或 Node.js。

Windows（PowerShell）：

```powershell
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
```

macOS 和 Linux：

```sh
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

也可以用包管理器安装。在 Windows 上使用 winget：

```powershell
winget install --id COCOTONE.Kompou
```

在 macOS 和 Linux 上使用 [Homebrew](https://brew.sh/)。在 macOS 上会同时安装 `kompou-gui`，在 Linux 上只安装命令。

```sh
brew install --cask cocotone/tap/kompou
```

**2. 打开新的终端，构建一个安装包。**

```sh
kompou init my-installer
cd my-installer
kompou build                # installer.msi，用于 Windows
kompou build --target pkg   # installer.pkg 及其卸载程序，用于 macOS
```

每种构建在三个系统上都能运行。生成的安装包会安装一个文本文件：打开 `installer.ts`，换成你自己的产品即可。[入门指南](docs/getting-started.md)从这里继续，一直讲到发布第二个版本。

[docs/install.md](docs/install.md) 说明脚本做了什么，以及如何在 CI 中固定版本、更新和卸载。不使用脚本的安装方法（winget、Homebrew、`.zip`、`.dmg`、`.tar.gz` 文件，以及 `.deb` 和 `.rpm` 包）也在其中。

> 本文是 [README.md](README.md)（英文）的翻译。如内容有出入，以英文版为准。文中链接的文档均为英文。

## Installer as Code

在你分发的程序中，安装程序是用户最先运行的一个。然而团队中了解其原理的人寥寥无几：能评审改动的人很少，出了问题能修复的人也很少。错误常常很晚才暴露，直到用户电脑上的升级失败。

我们认为，安装程序是产品代码的一部分，应当像其他代码一样编写、评审、测试，并在 CI 中构建。这就是我们开发 Kompou 的原因。

我们的目标是，编写产品的人也能编写它的安装程序：不必是 Windows Installer 专家，无论是独自一人、在团队中，还是与编码代理一起。

在开发过程中，我们坚持以下几点：

- **不隐藏任何内容。** 打开 `installer.ts`，就能看到什么内容安装到哪里。它可以与产品的源代码一起用 Git 管理，附带的 `kompou-gui` 编辑的也是这个文件。生成的 `.msi` 的每张表都可以读取为 JSON。
- **描述结果，而不是步骤。** 你写的是用户的电脑上会安装什么，工作由系统自带的安装器完成。脚本只用于它做不到的事。
- **先于用户发现错误。** Kompou 检查定义、安装包，以及从上一个版本的升级。每条错误都说明问题所在和修正方法。
- **不抛下已安装的用户。** 升级所依赖的 ID 在各版本之间保持不变。用其他工具制作的 `.msi` 也会连同 ID 一起接管，因此 Kompou 可以交付下一个版本。
- **共享专业知识。** 插件应放在哪里、运行时如何交付，都连同出处写下来，供人和编码代理使用。

## 工作原理

![把 installer.ts 和你的文件交给 kompou build，生成 .msi、.pkg 和 .dmg；.deb 和 .rpm 是实验性功能](docs/images/overview.svg)

你描述要安装的内容，Kompou 写出安装包。下面的定义把一个程序安装到 Program Files：

```ts
// installer.ts
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", // 由 `kompou guid` 生成，之后不要更改
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" },
  },
  features: { Main: { title: "My App" } },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "bin/myapp.exe" },
  },
});
```

- **键对应 Windows Installer 的表。** `directories` 写入 Directory，`components` 写入 Component，`registry` 写入 Registry。你对 Windows Installer 参考文档的了解可以直接使用；没有专用键的表，可以用 `product.table("AnyTable")` 写入。
- **升级不需要额外设置。** 组件 GUID 在各版本之间保持不变，新版本会替换旧版本。
- **一个定义可以用于所有系统。** `target()` 返回正在构建哪种安装包，因此文件夹和文件可以按系统区分：[examples/desktop-app](examples/desktop-app/installer.ts) 在 Windows 上安装程序及其开始菜单快捷方式，在 macOS 上安装 `.app`，在 Linux 上安装程序及其菜单项。

## 按目的查找

| | 使用 | 文档 |
| --- | --- | --- |
| **描述产品** | | |
| 安装文件、注册表键、快捷方式、服务、文件关联 | `defineProduct()` | [definition.md](docs/definition.md)、[cookbook.md](docs/cookbook.md) |
| 为 macOS 构建 | `--target pkg`、`--target dmg` | [macos.md](docs/macos.md) |
| 为 Linux 构建（实验性功能） | 启用 `KOMPOU_LINUX_TARGETS` 构建的 `kompou` 的 `--target deb`、`--target rpm` | [linux.md](docs/linux.md) |
| 显示安装程序对话框 | `ui: { dialogs: "setupType" }` | [ui.md](docs/ui.md) |
| 以多种语言发布 | `--culture ja-JP,en-US` | [localization.md](docs/localization.md) |
| 在安装过程中运行自己的代码 | JavaScript 自定义操作 | [custom-actions.md](docs/custom-actions.md) |
| **从现有内容开始** | | |
| 复制一个完整的项目 | 9 个示例 | [examples/](examples/README.md) |
| 打包音频插件（VST3、CLAP、AAX、LV2、Audio Unit） | `kompou init --practice` | [practices.md](docs/practices.md) |
| 迁移用其他工具制作并已发布的 `.msi` | `kompou import` | [migration.md](docs/migration.md) |
| **检查并发布** | | |
| 运行 Windows SDK 的 ICE 规则 | `kompou build --validate` | [diagnostics.md](docs/diagnostics.md) |
| 在发布前发现会破坏升级的改动 | `kompou build --baseline old.msi` | [cli.md](docs/cli.md#build) |
| 不安装就查看 `.msi` 会对电脑做什么 | `kompou inspect`、`kompou-gui` | [gui.md](docs/gui.md) |
| 对文件和安装包（`.msi`、`.pkg`、`.dmg`）签名，并为 macOS 公证 | `kompou build --signing signing.json` | [signing.md](docs/signing.md) |
| 在干净的 Windows 或 macOS 中测试安装和卸载 | `extras/` | [extras/](extras/README.md) |
| **自动化** | | |
| 让编码代理编写定义 | `llms.txt`、`--json-diagnostics` | [llms.txt](docs/llms.txt) |

[docs/README.md](docs/README.md) 列出所有页面。[types/msi.d.ts](types/msi.d.ts) 中的类型描述了完整的 API。

Kompou 不构建捆绑包（引导程序）、合并模块、补丁、转换和嵌入式 UI 处理程序。[替代做法](docs/cookbook.md#what-kompou-does-not-build)见 cookbook。

## 安装程序对话框

一行 `ui: { dialogs: "setupType" }` 就会加入从欢迎页面到修复和删除的完整向导，语言为英文或日文。文字和位图可以换成你自己的，也可以加入自己的页面。`kompou preview` 不安装任何东西，就能像下面这样把页面绘制为 SVG。

<p align="center">
<img src="docs/images/ui/setup-type/SetupTypeDlg.svg" width="380" alt="setupType 对话框集中的安装类型页面">
<img src="docs/images/ui/scope/ScopeDlg.svg" width="380" alt="scope 对话框集中的安装范围页面">
</p>

## 运行环境

每个系统都能构建所有类型的安装包。需要 Windows Installer 本身的功能只能在 Windows 上使用。

| | Windows 10、11 | macOS 11 或更高版本 | Linux |
| --- | --- | --- | --- |
| CPU | x64、x86、Arm64 | Apple 芯片、Intel | x64、Arm64 |
| 构建 `.msi`、`.pkg` 和 `.dmg` | 支持 | 支持 | 支持 |
| 构建 `.deb` 和 `.rpm`（实验性功能） | 需从源代码构建 | 需从源代码构建 | 需从源代码构建 |
| ICE 验证（`--validate`） | 支持，需要 Windows SDK | 不支持 | 不支持 |
| 桌面应用 `kompou-gui` | 自带 | 自带 | 包含在 `-gui`、`.deb` 和 `.rpm` 包中 |

其他差异见 [docs/platforms.md](docs/platforms.md)。

## 从源代码构建

在 Windows 上需要 Visual Studio 2022（C++ 桌面工作负载）、CMake 3.25 或更高版本和 Node.js：

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
```

在 macOS 和 Linux 上，`sh porting/build.sh` 会构建并测试 Kompou。其他 CPU、发布文件和测试见 [docs/build.md](docs/build.md#building-from-source)；内部原理见 [docs/architecture.md](docs/architecture.md)。

报告漏洞请见 [SECURITY.md](SECURITY.md)。

## 许可证

- Kompou（工具、类型定义和示例）：[MIT](LICENSE)
- 嵌入在使用脚本自定义操作或原生操作的安装包中的自定义操作宿主 DLL（`cahost/`）：[0BSD](cahost/LICENSE)，因此你发布的安装包无需附带 Kompou 的署名声明。它所包含代码的许可证，即 QuickJS（MIT）和 choc（ISC），作为资源保存在该 DLL 中。
- `site/` 中的产品页面（设计、文字、图片、样式和脚本）：不适用 MIT 许可证；版权归 COCOTONE, Inc. 所有，保留所有权利。见 [site/LICENSE.txt](site/LICENSE.txt)。
- 徽标中的文字取自 [Inter](https://rsms.me/inter/) SemiBold 的轮廓（[SIL Open Font License 1.1](https://openfontlicense.org)）；见 [docs/images/logo/outline-font.py](docs/images/logo/outline-font.py)。

> **免责声明：** Kompou 是一个独立的开源项目，与 Microsoft Corporation 及 Micro-Star International Co., Ltd. 没有任何关联，也未获得其认可或赞助。本文中的“MSI”仅指 Windows Installer 的安装包文件格式（`.msi`）。
