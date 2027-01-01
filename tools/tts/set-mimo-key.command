#!/bin/bash
# 密钥由系统在终端隐藏输入。/ Keychain prompts directly without echoing the key.
set -eu
if ! test -t 0; then
    echo "请在 Mac 的终端中打开此文件。"
    exit 1
fi
service=mogo-e4p.mimo-tts
account=MIMO_API_KEY
if /usr/bin/security find-generic-password -s "$service" -a "$account" >/dev/null 2>&1; then
    printf '本机已有小米听书密钥。替换请输入 YES，回车取消。\n'
    read -r confirm
    [[ "$confirm" = YES ]] || exit 0
fi
printf '%s\n' 'MOGO E4 Plus · 小米 MiMo 听书' \
    '请在 password 提示处粘贴小米普通 API Key（sk- 开头），按回车。' \
    '粘贴时不会显示字符。如需确认，请再次粘贴并回车。按 Ctrl+C 取消。' \
    '仅保存到本机 macOS 钥匙串，不会发起合成或写入阅读器。'
# -w 必须放最后，禁止在命令行传入密钥。/ Keep -w last so no secret appears in process arguments.
if ! /usr/bin/security add-generic-password -U -s "$service" -a "$account" -l 'MOGO E4 Plus · 小米 MiMo 听书' -T "" -w; then
    echo '未能保存，请检查登录钥匙串是否已解锁。'
    exit 1
fi
/usr/bin/security find-generic-password -s "$service" -a "$account" >/dev/null
echo '已保存。可以关闭此窗口。'
