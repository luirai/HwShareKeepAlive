<p align="center">
  <img src="src/native/app.png" width="96" height="96" alt="华为分享保活图标">
</p>

<h1 align="center">华为分享保活</h1>

<p align="center">
  华为分享自动关闭后，在后台重新开启。继续打字，不丢焦点。
</p>

<p align="center">
  <a href="https://github.com/luirai/HwShareKeepAlive/releases/latest/download/HwShareKeepAlive.exe"><strong>下载 Windows x64 版</strong></a>
  &nbsp; · &nbsp;
  <a href="https://github.com/luirai/HwShareKeepAlive/releases/latest">版本说明与校验值</a>
</p>

## 使用

1. 确认华为电脑管家可以手动开启华为分享。
2. 将 `HwShareKeepAlive.exe` 放在可写的固定目录，双击运行。无需安装或管理员权限。
3. 右键托盘里的双环图标，可暂停或恢复保活、立即开启一次、设置开机自启、查看运行记录或退出。

> **想关闭分享时，先暂停保活。** 手动关闭也会触发重开。保持开启会延长附近设备可发现这台电脑的时间，文件接收仍由电脑管家确认。

## 工作方式

工具监听分享状态，确认关闭且没有传输时，在临时桌面调用华为自带的分享窗口。它不切换当前桌面、不模拟键鼠，也不修改华为程序文件。锁屏或已有发送窗口时会等待。

已在 Windows 11 x64 和华为电脑管家 14.0.7.310 上验证。其他版本可能存在兼容性差异。本项目为第三方工具，不包含华为软件。

<details>
<summary>从源码构建</summary>

安装 Visual Studio 2022 Build Tools 的 x64 C++ 工具链和 Windows SDK，在仓库根目录运行 `.\src\native\build.cmd`。测试通过后，生成的单文件程序位于 `_wip\build\HwShareKeepAlive.exe`。

</details>
