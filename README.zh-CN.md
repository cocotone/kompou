<h1><img src="docs/images/logo/kompou-banner.svg" width="100%" alt="Kompou"></h1>

[English](README.md) | [日本語](README.ja.md) | **简体中文**

> **免责声明：** Kompou 是一个独立的开源项目，与 Microsoft Corporation 及 Micro-Star International Co., Ltd. 没有任何关联，也未获得其认可或赞助。本文中的“MSI”仅指 Windows Installer 的安装包文件格式（`.msi`）。

> 本文是 [README.md](README.md)（英文）的翻译。如内容有出入，以英文版为准。文中链接的文档均为英文。

用 TypeScript 编写的定义构建 Windows Installer（`.msi`）安装包；还可以从同一个定义构建产品的 macOS 安装包（`.pkg`）和磁盘映像（`.dmg`）。

```ts
// installer.ts
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}",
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

```console
> kompou build installer.ts --validate
built installer.msi (1 components, 1 files)
ICE validation: 0 error(s), 0 warning(s)
```

## Kompou 是什么

- **一个命令行工具。** `kompou.exe`（C++20，静态链接），另有可选的桌面应用。它用 Windows Installer API（`msi.dll`）写入数据库，用 `cabinet.dll` 写入 cabinet 文件，两者都是 Windows 自带的。
- **以 MSI 为本。** 定义中的每个键都与 Windows Installer 的一张表一一对应（`directories` → Directory，`components` → Component，`registry` → Registry，……），类型定义中的名称也与 Windows Installer 参考文档一致。
- **用表完成常见的安装工作：** 文件（含版本和哈希）、注册表、快捷方式、环境变量、Windows 服务、文件关联、COM 类、.ini 文件，以及对目标计算机的搜索（AppSearch）。安装包可面向 x64、x86 和 ARM64。
- **保留后门。** `product.table("AnyTable").add({...})` 可以向任意标准表（类型来自架构）或你自己的自定义表写入行。
- **默认是声明式的。** 脚本自定义操作需要明确选用。当某段脚本看起来在做标准表已经能做的事（注册表、文件、快捷方式、环境变量、服务等）时，`kompou build` 会给出警告。
- **安全的默认值。** 组件 GUID 由组件所安装的内容推导而来，因此在各版本之间保持不变。每个组件有一个键路径，序列号自动分配，8.3 短文件名自动生成，主要升级（Upgrade 表）默认开启。
- **可据以修正的诊断。** 每条错误都说明问题所在以及修正方法，ICE 验证的结果也是如此。`kompou build --validate` 会运行 ICE 规则（Windows SDK 中的 `darice.cub`）。
- **发布前检查。** `kompou diff old.msi new.msi` 和 `kompou build --baseline old.msi` 将安装包与上一版本比较，指出会破坏升级的改动（UpgradeCode、版本、组件规则）。
- **代码签名。** `kompou build --signing signing.json` 依次对安装包所安装的程序和脚本、自定义操作宿主、外部 cabinet 文件以及安装包本身签名，最后检查每一个签名。签名工具可以是 jsign、signtool 或任意命令；机密信息保留在环境变量中（[代码签名](#代码签名)）。
- **从其他工具迁移。** `kompou import product.msi` 把已发布的安装包还原为定义及其文件，保留 UpgradeCode、ProductCode 和组件 GUID；重新构建后与原安装包逐行一致（[迁移指南](docs/migration.md)）。
- **也为工具和 AI 代理而设计。** 提供严格的类型定义（[types/msi.d.ts](types/msi.d.ts)）、JSON 格式的诊断（`--json-diagnostics`）、所有表的 JSON 转储（`--dump-tables`）、简短的示例，以及 [docs/llms.txt](docs/llms.txt)。
- **用于现有安装包的工具。** `kompou validate` 对任意 `.msi` 运行 ICE 规则，`kompou dump` 将其表写为 JSON，`kompou strings` 生成用于翻译对话框的字符串文件，`kompou guid` 输出新的 GUID（[命令行](docs/cli.md)）。
- **安装程序对话框。** `ui: { dialogs: "setupType" }` 会加入一套完整的向导（欢迎、许可协议、文件夹或功能选择、进度、完成、更改/修复/删除），语言为英文或日文，可使用你自己的位图和文字，还可以加入自定义页面（`ui.pages`：编辑框、复选框、选项）。其他语言来自字符串文件：用 `--culture` 为每种语言构建一个安装包（[本地化](docs/localization.md)）。`kompou preview` 无需安装任何东西即可把对话框绘制为 SVG。
- **同一个定义也能生成 macOS 安装包。** `kompou build --target pkg` 写出 macOS 安装包（每个功能对应一个包和一个选项）及其卸载程序，`--target dmg` 写出同时包含两者的磁盘映像；不同之处用 `target()` 区分。两者都由 Kompou 自己写出，因此在 Windows、macOS 和 Linux 上得到相同的字节；`--signing` 可以对它们签名并公证（[macOS 安装包](docs/macos.md)）。从 v1.3.0 起的发布版本包含此功能。
- **桌面应用。** `kompou-gui.exe` 包含编辑器（编辑、构建 `.msi`、`.pkg` 或 `.dmg`、跳转到诊断位置）和预览器。预览器显示任意 `.msi` 会对这台电脑做什么：文件、注册表、快捷方式、服务、自定义操作、序列、对话框，以及卸载后残留的内容，而无需安装。`kompou inspect` 以 JSON 输出同样的报告。
- **从示例和实践开始。** 有 9 个完整的[示例项目](examples/README.md)。实践（practice）说明某类产品如何安装，每条事实都注明出处。`kompou init --practice audio-plugin` 根据你的回答写出音频插件（VST3、CLAP、AAX、LV2）的 `installer.ts`，`--practice audio-plugin-macos` 则写出 macOS 版（VST3、Audio Unit、CLAP、AAX、LV2）（[实践](docs/practices.md)）。

不在范围内：捆绑包（引导程序）、合并模块、补丁、转换和嵌入式 UI 处理程序（[替代做法](docs/cookbook.md#what-kompou-does-not-build)）。

<p align="center">
<img src="docs/images/ui/setup-type/SetupTypeDlg.svg" width="380" alt="setupType 对话框集中的安装类型页面">
<img src="docs/images/ui/scope/ScopeDlg.svg" width="380" alt="scope 对话框集中的安装范围页面">
</p>

## 工作原理

![kompou build 的流程](docs/images/pipeline.svg)

## 快速开始

![第一个安装包：创建、描述、构建、检查、安装、发布](docs/images/getting-started.svg)

系统要求：x64、x86 或 Arm64 上的 Windows 10/11。不需要 Node.js。ICE 验证需要 Windows SDK（仅其中的 `MsiVal2` 包）。

一行命令即可安装。脚本会把适合你系统的发布版放到用户文件夹中，并把 `kompou` 加入 PATH，无需管理员权限（[docs/install.md](docs/install.md)）：

```sh
# Windows（PowerShell）
irm https://raw.githubusercontent.com/cocotone/kompou/main/install.ps1 | iex
# macOS 和 Linux
curl -fsSL https://raw.githubusercontent.com/cocotone/kompou/main/install.sh | sh
```

也可以自己从 GitHub 发布页下载 `kompou.exe`，按你的 Windows 选择 zip：`kompou-<version>-win-x64.zip`、`kompou-<version>-win-x86.zip`（32 位 Windows）或 `kompou-<version>-win-arm64.zip`。每个 zip 都能构建 x64、x86 和 ARM64 的安装包（[哪个 Windows 用哪个 zip](docs/build.md#user-environments)）。zip 中还包含 `kompou-gui.exe` 和 [esbuild](https://esbuild.github.io/) 的 `esbuild.exe`。Kompou 用 esbuild 编译 `.ts` 定义，并在自己所在的文件夹中查找它，因此请把这三个文件放在一起。zip 的 `examples` 文件夹包含 [examples/](examples/) 中的安装包，可直接在 zip 的文件夹中构建：`kompou build examples/hello/installer.ts --validate`。`examples\build-all.bat [--validate]` 会把它们全部构建到 `examples\out\`。

要在干净的 Windows 上试用安装包，把它拖放到 `extras\sandbox-e2e\try-sandbox-e2e.bat` 上：它会在一次性的 Windows 沙盒中安装、检查并卸载该安装包，并列出残留的内容（Windows 11 22H2 或更高版本的专业版、企业版或教育版；[extras/sandbox-e2e](extras/sandbox-e2e/README.md)）。对于用 Visual C++ 构建的程序，把它们拖放到 `extras\vcredist\find-dependency.bat` 上：它会告诉你需要哪个 Visual C++ 运行库，以及如何随安装包一起提供（[extras/vcredist](extras/vcredist/README.md)）。

```console
> kompou init my-installer
> cd my-installer
> kompou build --validate
> msiexec /i installer.msi /l*v install.log
```

如果有 Node.js，也可以在项目中运行 `npm install`：`kompou init` 生成的 `package.json` 会在项目中固定 esbuild 的版本，并加入类型检查（`npm run typecheck`）。

**macOS 和 Linux**（次要平台）：`kompou` 也能在 macOS 11 或更高版本（Apple 芯片和 Intel，附带 `kompou-gui.app`）以及 x64 和 Arm64 的 Linux 上运行，使用 `kompou-<version>-macos-universal.dmg`、`kompou-<version>-linux-x64.tar.gz` 和 `kompou-<version>-linux-arm64.tar.gz`；要在 Linux 上使用 `kompou-gui`，请使用 `-gui` 包、面向 Debian 和 Ubuntu 的 `.deb` 包或面向 Fedora 的 `.rpm` 包。它从相同的定义构建相同的安装包。在 macOS 上，用 `kompou build --target pkg` 构建 `kompou init` 生成的项目。ICE 验证（`--validate`）和安装需要 Windows，另外还有少数差异：见 [docs/platforms.md](docs/platforms.md)。

![kompou 的命令及其读写的内容](docs/images/commands.svg)

- [docs/install.md](docs/install.md)：在 Windows、macOS 和 Linux 上一行安装 Kompou
- [docs/getting-started.md](docs/getting-started.md)：一步步制作第一个安装包
- [docs/definition.md](docs/definition.md)：`defineProduct` 的每个键及其对应的表
- [docs/cookbook.md](docs/cookbook.md)：常见产品的做法（桌面应用、服务、COM 服务器、按用户安装、多功能、VC++ 运行库、条件、共享组件）
- [docs/ui.md](docs/ui.md)：安装程序对话框（对话框集、品牌定制、文字、预览）
- [docs/localization.md](docs/localization.md)：用字符串文件构建其他语言的安装包
- [docs/custom-actions.md](docs/custom-actions.md)：JavaScript 自定义操作（立即、延迟、回滚）
- [docs/cli.md](docs/cli.md)：命令行参考
- [docs/signing.md](docs/signing.md)：代码签名（签名的对象、signing.json、CI）
- [docs/releasing.md](docs/releasing.md)：Kompou 本身如何发布和签名（发布工作流及其机密）
- [docs/gui.md](docs/gui.md)：桌面应用（编辑器和预览器）
- [docs/macos.md](docs/macos.md)：从同一个定义生成的 macOS 安装包和磁盘映像（`--target pkg`、`--target dmg`）
- [docs/uninstall.md](docs/uninstall.md)：Windows、macOS、Linux 的各种安装包格式能否由系统卸载，以及卸载后会留下什么
- [docs/practices.md](docs/practices.md)：实践，以及由实践生成的 `installer.ts`（音频插件和你自己的实践）
- [docs/diagnostics.md](docs/diagnostics.md)：错误代码、lint 规则和 ICE 验证策略
- [docs/migration.md](docs/migration.md)：把已发布的产品从其他工具迁移到 Kompou
- [docs/compatibility.md](docs/compatibility.md)：1.x 中保持兼容的内容和已弃用的内容
- [docs/security.md](docs/security.md)：自定义操作和原生操作的安全模型、签名以及 SBOM；报告漏洞请见 [SECURITY.md](SECURITY.md)
- [docs/architecture.md](docs/architecture.md)：Kompou 的内部原理及设计决策
- [docs/build.md](docs/build.md)：构建环境和用户环境、预设、发布文件、测试以及交叉测试
- [docs/platforms.md](docs/platforms.md)：macOS 和 Linux 上的 Kompou，以及与 Windows 的差异
- [docs/llms.txt](docs/llms.txt)：面向 AI 代理和其他工具的简明摘要
- [docs/samples/](docs/samples/)：可构建的简短示例
- [examples/](examples/README.md)：完整的示例项目及各自展示的内容，包括[对话框展示](examples/ui-showcase/README.md)
- [extras/sandbox-e2e](extras/sandbox-e2e/README.md)：在 Windows 沙盒中安装、检查并卸载安装包
- [extras/tart-e2e](extras/tart-e2e/README.md)：在 macOS 虚拟机中安装、检查并卸载 `.pkg` 或 `.dmg`
- [extras/vcredist](extras/vcredist/README.md)：找出程序需要哪个 Visual C++ 运行库，并随安装包提供

## 从示例或实践开始

**示例。** [examples/](examples/README.md) 中有 9 个完整的项目：从只有一个文件的 `hello`，到使用大多数功能的 `full`、每种语言一个 `.msi` 的 `localized-msi`，一个 `.pkg` 包含三种语言的 `localized-pkg`，以及展示所有对话框集的 `ui-showcase`。`hello`、`desktop-app` 和 `audio-plugin` 用一个定义生成 `.msi`、`.pkg` 和 `.dmg`。可以直接构建，也可以复制一个再修改。在 kompou-gui 中，**Examples** 菜单会把示例复制到 `Documents\Kompou Examples` 并打开。

![示例及各自展示的内容](docs/images/examples-catalog.svg)

**实践。** 实践说明某类产品在 Windows 或 macOS 上如何安装，每条事实都注明出处。`kompou init --practice` 根据实践和你的回答写出产品的 `installer.ts`，每个文件夹都附有其依据的事实作为注释。Kompou 自带 Windows（VST3、CLAP、AAX、LV2）和 macOS（VST3、Audio Unit、CLAP、AAX、LV2）音频插件的实践，你也可以添加自己的实践（[docs/practices.md](docs/practices.md)）。

```console
> kompou practices
> kompou init my-plugin --practice audio-plugin --set "vendor=My Company" --set "plugin=My Plug-in" --set formats=vst3,clap
> cd my-plugin
> kompou build --validate
```

在 kompou-gui 中：**Practices** › **New installer…**。

![实践和你的回答生成 installer.ts，kompou build 生成安装包](docs/images/practices-overview.svg)

## 代码签名

要签名的内容写在定义中；由谁签名写在 `signing.json` 中，通过 `--signing` 传入。不加 `--signing` 时，同一个定义会构建未签名的安装包。

```ts
export default defineProduct({
  // ...
  signing: { description: "My App", url: "https://example.com", exclude: ["vendor/**"] },
});
```

```console
> kompou build --signing signing.json --dry-run     （计划：要签名的内容，以及其余内容不签名的原因）
> kompou build --signing signing.json
```

Kompou 把 File 表和 Binary 表中的 PE 文件（按文件头识别）和脚本（`.ps1`、`.psm1`、`.psd1`、`.vbs`、`.wsf`）复制到暂存文件夹并对副本签名（默认情况下，已签名的文件保持原样），用这些副本构建安装包，再对外部 cabinet 文件和安装包签名，并检查安装包中没有遗漏未签名的内容。输入文件始终不会被修改。signing.json 中不含机密信息：只写存放机密的环境变量名，其值在输出中会被遮盖。下面是三种常见配置，都使用 [jsign](https://ebourg.github.io/jsign/)（Java 8 或更高版本）：

**PFX 文件**（本地构建）：

```json
{
  "signer": "jsign",
  "jsign": { "jar": "C:/tools/jsign-7.6.jar" },
  "keystore": { "type": "pkcs12", "file": "C:/secure/codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
  "timestamp": { "urls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"] }
}
```

**Azure Artifact Signing**（令牌通过 `az account get-access-token --resource https://codesigning.azure.net --query accessToken -o tsv` 获取）：

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "artifactSigning",
    "endpoint": "weu.codesigning.azure.net",
    "account": "contoso-signing",
    "profile": "contoso-public",
    "accessTokenEnv": "AZURE_CODESIGNING_TOKEN"
  },
  "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }
}
```

**SSL.com eSigner**：

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "esigner",
    "credentialId": "8b072e22-7685-4771-b5c6-48e46614915f",
    "usernameEnv": "ES_USERNAME",
    "passwordEnv": "ES_PASSWORD",
    "totpSecretEnv": "ES_TOTP_SECRET"
  },
  "timestamp": { "urls": ["http://ts.ssl.com"] }
}
```

signtool（PFX、证书存储，或使用 Microsoft 的 dlib 的 Artifact Signing）以及其他任何签名命令也都可以使用。在 CI 中，`kompou stage` 和 `kompou sign --stage payload|msi` 可以拆分构建，让持有凭据的作业只负责签名。参见 [docs/signing.md](docs/signing.md)。

## 从源代码构建

要求：Visual Studio 2022（MSVC，“使用 C++ 的桌面开发”工作负载）、CMake 3.25 或更高版本、Node.js（用于 esbuild 和类型检查）。唯一的 C++ 依赖 choc（包含 QuickJS）由 CMake 下载。x86 构建树还会下载 WebView2 SDK，以获得 32 位 `kompou-gui.exe` 所用的 WebView2 加载器（[cmake/Dependencies.cmake](cmake/Dependencies.cmake)）。

```console
> npm ci
> cmake --preset x64
> cmake --build --preset x64-release
> ctest --preset x64-release
> npm run typecheck
```

`scripts/build-cli.bat` 运行上面两个 CMake 步骤，把 `kompou.exe` 复制到 `.out/cli/x64/`，并在旁边放上 `node_modules` 中的 `esbuild.exe` 及其许可证（项目没有自己的 esbuild 时，kompou 会使用它）。`scripts/build-examples.bat` 以 ICE 验证构建 [examples/](examples/) 中的每个安装包，并复制到 `.out/examples/<platform>/`（缺少 `node_modules` 时会运行 `npm ci`）。它使用 `build/<arch>/src/Release/` 下已构建的 `kompou.exe`，在 x64、x86 和 arm64 中选择这台电脑能运行的那个（优先与电脑相同的架构）；只有一个都没有时才运行 `scripts/build-cli.bat`，找到的不会重新构建。`scripts/build-gui.bat` 构建 `kompou-gui.exe` 并复制到 `.out/gui/x64/`。

工具位于 `build/x64/src/Release/kompou.exe`。自定义操作宿主 DLL 会同时构建，并嵌入 `kompou.exe`。要同时嵌入 x86 和 ARM64 的宿主（需要 MSVC ARM64 生成工具），请先构建它们：

```console
> cmake --preset x86 && cmake --build --preset x86-release
> cmake --preset arm64 && cmake --build --preset arm64-release
> cmake --preset x64-all-hosts && cmake --build --preset x64-all-hosts-release
```

x86 和 ARM64 的 `kompou.exe` 与 `kompou-gui.exe` 在上述 x64 构建之后，从 `build/x86` 和 `build/arm64` 构建树生成（它们嵌入 x64 构建的宿主），输出在 `build/<arch>/src/Release/`。

```console
> cmake --preset x86-all-hosts && cmake --build --preset x86-all-hosts-release
> ctest --preset x86-all-hosts-release
> cmake --preset arm64-all-hosts && cmake --build --preset arm64-all-hosts-release
```

`ctest --preset arm64-all-hosts-release` 在 Arm64 电脑上运行 ARM64 的测试。

发布版由 `.github/workflows/release.yml` 构建，需手动启动（Actions 标签页 → Release → Run workflow，并填写版本）。它会调用 `release-windows.yml`、`release-macos.yml` 和 `release-linux.yml`，这三个工作流也可以单独启动，只重新生成某一个操作系统的文件；三个系统的文件都上传后，草稿发布才会公开，并在此时创建 `v<version>` 标签（[docs/releasing.md](docs/releasing.md)）。`scripts/build-release.bat` 在本地的 `.out/release/` 中生成同样的文件：`kompou-<version>-win-x64.zip`、`-win-x86.zip` 和 `-win-arm64.zip`（各含对应 CPU 的 `esbuild.exe`）以及 `SHA256SUMS-windows.txt`。缺少 `node_modules` 时它会运行 `npm ci`，然后运行类型检查、上述构建、这台电脑能运行的测试，以及 [tools/package-release.ps1](tools/package-release.ps1)（工作流也使用的打包脚本）。`--skip-tests` 跳过测试；`--install-tests` 加入 [tests/security/tamper.ps1](tests/security/tamper.ps1)，它会安装和卸载测试安装包。生成的内容取决于电脑（例如，没有 MSVC ARM64 生成工具的 x64 电脑不会生成 ARM64 的 zip）；所有情况列在 [docs/build.md](docs/build.md#build-environments) 中。要用你自己的证书签名，`scripts/workflow-windows.bat` 一次完成构建、签名和打包（其他安装包使用 `scripts/workflow-macos.sh` 和 `scripts/workflow-linux.sh`），证书和密码保存在 git 忽略的 `.secrets/workflow.json` 中（[docs/build.md](docs/build.md#local-signed-releases)）。

macOS 和 Linux 的构建来自 [porting/](porting/README.md)，不会改动上面的 Windows 构建；构建方法见 [docs/platforms.md](docs/platforms.md#building-from-source)。

## 许可证

- Kompou（工具、类型定义和示例）：[MIT](LICENSE)
- 嵌入在使用脚本自定义操作或原生操作的安装包中的自定义操作宿主 DLL（`cahost/`）：[0BSD](cahost/LICENSE)，因此你发布的安装包无需附带 Kompou 的署名声明。它所包含代码的许可证，即 QuickJS（MIT）和 choc（ISC），作为资源保存在该 DLL 中。
- `site/` 中的产品页面（设计、文字、图片、样式和脚本）：不适用 MIT 许可证；版权归 COCOTONE, Inc. 所有，保留所有权利。见 [site/LICENSE.txt](site/LICENSE.txt)。
- 徽标中的文字取自 [Inter](https://rsms.me/inter/) SemiBold 的轮廓（[SIL Open Font License 1.1](https://openfontlicense.org)）；见 [docs/images/logo/outline-font.py](docs/images/logo/outline-font.py)。
