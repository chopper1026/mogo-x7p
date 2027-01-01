// 听书正文净化：剥离小米标签冲突括号、图片占位符与精排装饰符。
// TTS text sanitizer: strip MiMo-conflicting tags/brackets, image placeholders and decorative marks.
#pragma once
#include <stdbool.h>
#include <stddef.h>

/// 清洗送往语音合成的文本片段；保留合法 UTF-8，返回写入字节数（不超 dst_cap）。
/// Sanitize a phrase for TTS synthesis, preserving valid UTF-8 and returning written bytes (<= dst_cap).
size_t tts_sanitize_phrase(const char *src, size_t src_len, char *dst, size_t dst_cap);

/// 判断原文经清洗后是否仍含可朗读文字（汉字、字母、数字等）。
/// Return whether the text retains any speakable content (CJK, letters, digits, etc.) after sanitization.
bool tts_has_speakable_text(const char *src, size_t src_len);
