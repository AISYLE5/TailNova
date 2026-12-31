# 打包测试

从仓库根目录运行。统一入口及其他测试见[测试指南](../README.md)。

## 离线夹具

```sh
python tests/packaging/test.py offline
```

覆盖核心种子、版本和架构、打包 CLI、校验清单、缓存预览与清理、归档校验、签名与应用发布门禁、DEB 布局及文件权限。使用临时目录与合成数据，不依赖编译器、SDK、真实安装包、网络或系统服务；实际签名防篡改测试需 OpenSSL，缺失时会明确跳过该项。

## 制品静态检查

```sh
python tests/packaging/test.py artifacts
```

只读验证已有的七件安装包、ZIP/APK CRC、平台及聚合 SHA-256 清单（APK 单独清单存在时一并核对）。可通过 `--dist` 及 `--version` 选择指定目录和版本。不触发构建、安装或发布。

验证两端安装包内容：

- **Windows：** `python tests/desktop/windows/package-arch.py amd64 dist/TailNova-1.0.0-amd64.exe`（按实际架构、版本替换）。与已构建的原生 GUI、核心种子和更新器比对 NSIS 内容；`--release` 指定另外准备的核心候选目录。不查询 SCM。
- **Linux：** `python3 tests/packaging/desktop-core-smoke.py dist/TailNova-1.0.0-amd64.deb`（按实际版本、架构替换）。使用 dpkg-deb 核对元数据、依赖、公共目录及 ELF 架构，默认不执行包内程序。

仅在独立、离线且同架构的 Linux VM 中向 desktop-core-smoke.py 添加 `--vm-daemon`，启动包内守护进程验证私有空状态及 LocalAPI；不登录、不使用真实 VPN 接口、不安装系统服务。

正式候选还需通过 `python tests/run.py release`，核查正式签名身份、安装包签名清单及四份候选清单，详见[独立签名](../../docs/CORE-UPDATES.md#首次安装制品的独立签名)。
