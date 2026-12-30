# 投屏连接离线回归测试

本仓库在 `qtscrcpy-core` 分支维护基于 [QtScrcpyCore](https://github.com/barry-ran/QtScrcpyCore) 的连接修复，主工程通过子模块固定具体提交。已有工作区首次切换到此版本时，先保存子模块内的本地修改，再在仓库根目录同步地址并检出对应版本。

```powershell
git submodule sync -- QtScrcpy/QtScrcpyCore
git submodule update --init -- QtScrcpy/QtScrcpyCore
```

在仓库根目录运行。示例使用 Visual Studio 2022、Qt 5.15.2 和 Qt Test。

```powershell
$qt = 'D:/Program Files/Qt/5.15.2/msvc2019_64'
$env:QT_QPA_PLATFORM_PLUGIN_PATH = "$qt/plugins/platforms"
$env:QT_QPA_FONTDIR = "$env:windir/Fonts"
cmake -S . -B build-connection -G "Visual Studio 17 2022" -A x64 "-DCMAKE_PREFIX_PATH=$qt" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DQTSCRCPY_BUILD_CONNECTION_TESTS=ON
cmake --build build-connection --config RelWithDebInfo --target connection_tests --parallel 4
ctest --test-dir build-connection -C RelWithDebInfo -R '^connection$' --output-on-failure
Get-Content build-connection/QtScrcpy/connection-results.txt -Encoding UTF8
```

测试程序用自身的子进程模拟 ADB，配置和命令记录写入临时目录。握手测试只使用本机回环端口，无需接入手机。覆盖以下行为。

- 列表内容未变时不重建，列表顺序变化后按序列号保留选择。重复双击不会再次推送，停止后可立即重连。
- 同时启动两台设备时分配不同端口。模拟慢启动及分段到达的视频头，验证控制通道和视频通道就绪后才通知连接成功。
- 反向连接等待 5 秒后切换到正向连接。模拟设备尚未监听时断开首次探测，验证再次探测、视频和控制通道顺序及隧道清理。
- 正向端口分配途中取消时移除迟到的映射。设备端进程提前退出时最多重试一次，最终失败后释放序列号。
