<p align="right">
  <strong>简体中文</strong> · <a href="TANYA_GEE.md">English</a>
</p>

# NEX AI：xiaozhi.me 语音智能体

Pasport Solat 的第三个页面直接连接用户在 [xiaozhi.me](https://xiaozhi.me) 上的智能体，
无需电脑或中继，只需要 Wi-Fi。

## 首次使用（绑定）

1. 设置 Wi-Fi 名称和密码：`idf.py menuconfig` → **Pasport Solat**。
2. 烧录后打开 **NEX AI** 页面（在 PASPORT 页按两次 DOWN）。
3. 屏幕显示 `KOD AKTIF: 123 456`。在 xiaozhi.me 打开你的智能体，选择“添加设备”，
   输入该验证码。屏幕随后显示 `SEDIA!`。

绑定由 xiaozhi.me 保存（设备 MAC 加上保存在 NVS 命名空间 `xz` 中的 Client-Id），
因此验证码只出现一次。

## 按键

| 按键 | 动作 |
| --- | --- |
| 按住 OK | 说话；松开即发送 |
| GEE 说话时按 OK | 打断并重新提问 |
| 长按 DOWN | 开始新对话 |
| 单击 UP / DOWN | 切换到其他页面（立即断开智能体，15 秒后关闭 Wi-Fi） |

## 工作原理

`ps_xz.c` 遵循公开的 xiaozhi 设备协议（WebSocket，协议版本 1）：

- 向 `CONFIG_PS_XZ_OTA_URL` 发起 HTTPS 签到，返回激活码，绑定后返回 WebSocket 地址和令牌。
  服务器提供的固件更新会被忽略。
- 按住 OK：16 kHz 麦克风 → Opus（60 ms，复杂度 0）→ 二进制帧，位于 `listen start` /
  `listen stop` 之间（手动模式）。
- 回答：`stt` 文本、`tts sentence_start` 文本，以及在 16 kHz 解码的 Opus 语音。
- MCP：设备提供工具 `self.pasport.waktu_solat`，智能体可以读取设备上保存的当日 JAKIM 礼拜时间。

纯逻辑辅助函数（`xz_proto.c`）由 `tests/test_xz_proto.c` 覆盖。工作任务（26 KB 栈）、
Opus 编解码器和 TLS 会话只在使用该页面时存在。智能体的文字以 ASCII 显示；像素字体缺少的字符显示为 `?`，
表情符号会被省略。
