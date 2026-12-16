/* Tears of the Kingdom 1.4.3's button-prompt cache hook: its addresses for prompt_cache.h. */
#pragma once
#include "prompt_cache.h"
#include "text_padding_v143.h"

#if !TARGET_OS_IPHONE
static const PromptCacheSites V143_PROMPT_SITES = {
    .name = "1.4.3", .calls = {0xc624e8, 0xcd87fc}, .original = 0xcd8810, .map = 0x10b6344,
};
static void prompt_cache_install(Module *m) {
    if (!PAD_V143_TAIL_FITS(m)) runtime_fail("prompt cache: no veneer space");
    const size_t stub = PAD_V143_BASE(m) + PAD_V143_PROMPT;   /* text_padding_v143.h */
    prompt_cache_hook(m, &V143_PROMPT_SITES, stub, PAD_V143_BASE(m) + PAD_V143_PROMPT + PAD_V143_PROMPT_LEN);
}
#else
static void prompt_cache_install(Module *m) { (void)m; }
#endif
