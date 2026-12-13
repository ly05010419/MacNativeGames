# 预编译着色器翻译器

`totk_xlate` 和 `totk_xlate.sha256` 是指向 `games/ori/prebuilt/macos-arm64` 的链接：潜水员戴夫用 Ori 的同一份
着色器翻译服务（`totk_xlate --service`，arm64 macOS NativeAOT 程序，不是游戏代码，也不含游戏着色器），逐字节相同，
代码身份不变，所以翻译器账本 `tools/translator_changes.json` 只记 Ori 那一份。`make runtime` 核对 SHA-256 后
复制到本地构建目录；常规 App 构建和运行都不需要 .NET。

源码、补丁和重建脚本在 `games/ori/tools/totk_xlate`。翻译器不随这个游戏改动：要改它，按仓库的翻译器规则改 Ori
那一份（`tests/test_translator_changes.py`）。
