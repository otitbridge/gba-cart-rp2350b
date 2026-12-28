#ifndef WEACT_GREETING_H
#define WEACT_GREETING_H
#include <stdint.h>
#define VOICE_KANA(ch) ((ch) - 0x3040)
static const uint8_t voice_greeting[] = {
    VOICE_KANA(U'こ'),VOICE_KANA(U'ん'),VOICE_KANA(U'に'),VOICE_KANA(U'ち'),VOICE_KANA(U'は'),88,VOICE_KANA(U'げ'),87,VOICE_KANA(U'む'),VOICE_KANA(U'ぼ'),87,
    VOICE_KANA(U'い'),VOICE_KANA(U'あ'),VOICE_KANA(U'ど'),VOICE_KANA(U'ば'),VOICE_KANA(U'ん'),VOICE_KANA(U'す'),VOICE_KANA(U'で'),VOICE_KANA(U'す'),89,
};
#endif
