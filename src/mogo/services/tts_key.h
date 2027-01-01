#pragma once
#include "tts_provider.h"
enum { TTS_WEB_PENDING=1,TTS_WEB_RUNNING,TTS_WEB_OK,TTS_WEB_KEY,TTS_WEB_LIMIT,
       TTS_WEB_TIMEOUT,TTS_WEB_AUDIO,TTS_WEB_FAILED,TTS_WEB_SAVED,TTS_WEB_DELETED };
bool tts_load_key_for(uint32_t session,char key[TTS_KEY_BYTES]);
bool tts_key_publish(uint32_t session,const char *key);
bool tts_key_delete_for(uint32_t session);
unsigned tts_web_event(void);
uint32_t tts_web_card(void);
void tts_web_publish(uint32_t session,unsigned status);
bool tts_web_update(unsigned previous,unsigned status);
const char *tts_web_status(void);
