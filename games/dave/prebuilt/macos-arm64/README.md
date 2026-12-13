# 预编译着色器翻译器

`totk_xlate` 是供宿主调用的 arm64 macOS NativeAOT 工具，运行方式为
`totk_xlate --service`。它转换玩家在本机提取的 Maxwell 着色器；
**这个二进制不是游戏代码，也不包含预置游戏着色器**。
常规 App 构建无需 .NET，运行 App 也无需 .NET 或 Python。

该文件及 `totk_xlate.sha256` 原样复制自 MacNativeGames 提交
`9fe3fdc1d08ce5e1a64d120f257d79cc2dc7c0ca` 的 `games/ori/prebuilt/macos-arm64`。
`make runtime` 核对 SHA-256 后才复制到本地构建目录；本次没有修改或重建此二进制。
其 Ryujinx 着色器译码部分采用 MIT 许可，保留的服务源码及补丁位于
`../../tools/totk_xlate`；完整来源见本游戏的 `COPIES.md`。

上游目录记录过维护者对该工具的重建和着色器输出一致性测试；这些是上游证据，
不代表本次已对全部 Dave 着色器执行同样覆盖的验证。

如果要修改翻译服务：

1. 独立准备对应版本的 Ryujinx 源码到 `games/dave/tooling/ryujinx`。
2. 安装 .NET 10，运行 `games/dave/tools/totk_xlate/publish_native.sh`。
3. 候选会生成在本游戏的 `build/translator-candidate.*`，不会覆盖此目录或其他游戏。
4. 比较新旧工具对同一批本地着色器的 MSL、SPIR-V 和反射输出，确认后再更新二进制和 SHA-256。

NativeAOT 构建可能受路径等因素影响，不保证重建二进制逐字节相同。当前可选重建脚本
只做了语法检查，没有执行 .NET 重建；不要将未验证的候选直接作为已验证工具分发。
