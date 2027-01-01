#include "vr_labo.h"
#include <TargetConditionals.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

unsigned char vr_labo_option_permitted(unsigned char show_error) {
    (void)show_error;
    return 0;
}

int vr_labo_enabled(void) {
#if (defined(GAME_BOTW) || defined(GAME_BOTW2)) && TARGET_OS_OSX
    if (getenv("TOTK_EXPORT_IOS")) return 0;
    const char *control = getenv("TOTK_VR_CONTROL");
    return control && *control;
#else
    return 0;
#endif
}

static _Atomic int active;
int vr_labo_active(void) { return atomic_load(&active)&&vr_labo_enabled(); }
void vr_labo_begin(void) { atomic_store(&active,vr_labo_enabled()); }
void vr_labo_end(void) { atomic_store(&active,0); }

int vr_labo_shader_pair(const char *vertex, const char *fragment) {
#ifdef GAME_BOTW2
    /* BW2 NVN2 (nvn2-ctl48-zero-08-20-30): agl_technique_pfx.sharcb prog[15] fxaa BAHS 2004/2005 (1.9.0 5e9f5716/bd7ffdd4). */
    static const char vs[] = "72636fadbfc93d18a70a0952bf68eb2ccde0b9c76f05658d5e74a72fcb35155a";
    static const char fs[] = "a2047493adbd566afca670cd8305c2a6bf52cec94c96cf258aeac267c21fcd5d";
#else
    static const char vs[] = "5e9f57168d89a543a537832326b844bcba3255df655c10dc9359cb195304e897";
    static const char fs[] = "bd7ffdd435c6c3bc997653d5fb9a0cc7f2f411dd51ce88c3cafe6574c8624908";
#endif
    return vertex && fragment && strlen(vertex) >= 64 && strlen(fragment) >= 64 &&
           !memcmp(vertex, vs, 64) && !memcmp(fragment, fs, 64) &&
           (!vertex[64] || vertex[64] == '-') && (!fragment[64] || fragment[64] == '-');
}
/* A shader's full identity, with or without the translator's suffix. */
static int key_is(const char *have, const char *want) {
    return have && strlen(have) >= 64 && !memcmp(have, want, 64) && (!have[64] || have[64] == '-');
}
/* Each game version ships its own compiled lens, mask and UI programs. The 1.9.0 identities were read from complete
   frames of the world, inventory and map (2026-11-22, run keys01): with only 1.6.0's here, 1.9.0 never captured its eyes
   and the headset showed the whole two-lens window on a flat panel. */
int vr_labo_lens_pair(const char *vertex, const char *fragment) {
#ifdef GAME_BOTW2
    /* BW2 NVN2: uking_pass_shader.sharcb prog[33] hdr_compose Labo lens LUT variations (all 4 share unique lens VS bbf412fa):
       mode 3 (BAHS 556/557, SDR primary = 1.9.0 4e08f0d8/9c805367), mode 2 (554/555, SDR alt),
       mode 7 (564/565, HDR alt) and mode 8 (566/567, HDR primary). */
    static const char *const pairs[][2] = {
        {"bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4", "6b6b84c96d1860daf15e6fe98af109cd2d58a3a69e004d7effbeb2bd470fc08e"},
        {"bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4", "d81c99a2cd2643d4164b07bcbc9f95ff6f1a32479a4bae2a0b25ada50d51370d"},
        {"bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4", "e1a6d73762b9897aa32987dceff63d4ce1a7e6ffc5fe61ab9dd96582836df9a9"},
        {"bbf412face83508731acdbde85c6afc0388fa677ec5624f90d8dd83460efb7a4", "1baae46b68bbc632539b38d01518bd13669f5dc23946844c9167d1f64d4b7c2c"},
    };
#else
    static const char *const pairs[][2] = {
        {"e0467470d532d62384dd46e87619cab73382a02de7d51a1522c0bd23c404245b", "cfa1bb2deb2e2cc1b367027250a3c03c4a48d105ecda5262a96b2c96d708918e"},
        {"4e08f0d81ca7280655a107f48dbba6363b0bdf6c5e07c9280c3447878a69675c", "9c8053675febfbb451eb9a9d6abf807e7f7e43045b663c6fc4b4c0fe381403e6"},   // 1.9.0
    };
#endif
    for (unsigned i = 0; i < sizeof pairs / sizeof *pairs; i++)
        if (key_is(vertex, pairs[i][0]) && key_is(fragment, pairs[i][1])) return 1;
    return 0;
}
/* The native comfort mask is a separate draw before the lens LUT. Its exact
   shader pair is omitted because Quest supplies its own display optics. */
int vr_labo_mask_pair(const char *vertex,const char *fragment) {
#ifdef GAME_BOTW2
    /* BW2 NVN2: uking_pass_shader.sharcb prog[33] hdr_compose mode 4 BAHS 558/559 (1.9.0 1f037afb/71f5167f). */
    static const char vs[]="6567c551601f7e28de9b08f072e8173d8e1d690f115d4be89f794deab623076b";
    static const char *const fs[]={
        "807a5846ecde9a52d7c914fcbe3dcd5865cb5cd81d5d9afc5093cf13cb70763a",
    };
#else
    static const char vs[]="1f037afbe71a66f468ae9bb31a29e6198278c99957d7cec2642c69c49cb3c13d";
    static const char *const fs[]={
        "eaa948a4d4c418616c67016b2ae92ad64c55dbf060a320710585da88c29e40be",
        "71f5167fe36c717fe88e94dc48a6a0f820ef7f5c797d4241653cb7527424dc87",   // 1.9.0: menus only, the last draw into the canvas
    };
#endif
    if(!key_is(vertex,vs))return 0;
    for(unsigned i=0;i<sizeof fs/sizeof *fs;i++)if(key_is(fragment,fs[i]))return 1;
    return 0;
}
/* Original UI vertex programs recorded writing both halves of the native
 * canvas in the inventory and map. Full shader identities, never size alone. */
int vr_native_ui_vertex(const char *vertex) {
#ifdef GAME_BOTW2
    /* BW2 NVN2: all 6 nn::ui2d built-in VS (main.elf ui2d_BuildinShader_Nvn2_Binary progs 0..27) and both
       layout archive VS (Pack/Bootup.pack/Layout/Common.sblarc/bgsh/__ArchiveShader.bnsh progs 0..19). */
    static const char *keys[] = {
        "b903380d47275659348b84f4f5778b92b5641d112d95d90d76f4ff24a92a928e",   // ui2d prog 0
        "736cc3aa047d6dd95266490b26bd6a1819c4cef53bf26e56cd253015cf5b2c1e",   // ui2d prog 1
        "c31757da3e933c347e748665e4a039d94bbda216968b0a07a21660ca5a02fd51",   // ui2d progs 2..13
        "82ef8c1458c8d9386bcee06842a49bb198f7396cd79f8a102b446cdab4987a2e",   // ui2d prog 14
        "ea5e265d6fec4b028ae1b1f43109836707b9711f85dd7658f8224b0139b01a51",   // ui2d prog 15
        "34a15a46d389a8f56569673e91e04ca94f0919e29d13d0b82c23298c4d5effdd",   // ui2d progs 16..27
        "890f8af129df958aeb20fbcd26a2e9c7fb3ff2dcb2bd877d320a1bc7b120d75e",   // Common.sblarc even progs
        "8a37fd3f319378dc64f419da3c981e9e9081a15e9d8fe225f50ec42978eff7a6",   // Common.sblarc odd progs
    };
#else
    static const char *keys[] = {
        "62f5ad35ffe7b2699c002728041fb83bd2b941b19d1936a4b369eeecab6e879d",
        "35e3c8217a496bdefd3393f2a514ff1d8c54958d28a12c0e7ccaee5445e97132",
        "af24932849a17f4d5d0635e5f090bd65004f8d6eeead7e2ad42d6ff38f3c77ab",
        "0efd7d0b6c368cb1be82333ee021ec0b864b407c3e466fcd0d2ec36ae048a5a9",
        "3bd85812eda98e6b0cd7d9588176769c44f22b30f0bfe4d9b856f76e1524589c",
        "5ecc10804849bfbbdf9f99aef7390db2a4ee83ede9f4cd42f5a7053976380881",
        "46c3223d1857bf0995ce7478539cdad47a170f10ae7c5f51061e9dda83774713",
        /* 1.9.0: every program that writes both halves of the canvas with the widget contract (CB0 560 bytes, CB10 32
           bytes holding the eye's side, not instanced). */
        "4fb3d55c477452767c643bc21cbd1619915cd8b7e9b1ff3f4d7e1a77e4794959",
        "51deaed0b27374b944d36f6520039557b445d249cf8c19c2a11c220e54b8757e",
        "5275c47bd2f93f126fe5d71bb229c48c878c6a24e358848294dd586c78a37cbc",
        "71018be49e22ab4af9a72c2614ebf8fefa671d8aa8cf7076b21f4e0f6b76c935",
        "78a4ace2913b091d3bb0773f6b5757ca176f13b969b227c6f931c8a465995c7a",
        "86208e96540877ab003e352d6430874e039bfc204bee1e962c33e90516568fc9",
        "9f8de48697e031b51142e2c467de02774e41e6b6bcc302434c3dbddbcf3ed5f2",
        "a983fef957911db822215a147b305c1c55bb27963360e71ccf7ce915a1f287b1"
    };
#endif
    for (unsigned i=0;i<sizeof keys/sizeof *keys;i++)
        if (key_is(vertex,keys[i])) return 1;
    return vr_native_ui_text_vertex(vertex);
}
/* Instanced glyphs use a precombined P*model in CB0 (128 bytes), but the
 * same canvas/eye UI camera and the same native-eye CB10 as the widgets. */
int vr_native_ui_text_vertex(const char *vertex) {
#ifdef GAME_BOTW2
    /* BW2 NVN2: main.elf font_BuildinShader_Nvn2_Binary progs 0..2 and 3..5. */
    static const char *const keys[]={
        "3a52bbbb5ea8f23436065605db354f73c651ef308c2deb7829873b253dcddc3e",
        "720025a9d76c5c474fc0999b3e1042437fc63ab8e11c7b99f1ecad92d6ab9bb2",
    };
#else
    static const char *const keys[]={
        "d80c41a52116d05812af0999ebe1f6c4351a750d80d7bb4e33f30df8dc019929",
        "21fe759b8114941c46161cc7f5dad84707fa4c2540674cdc5ea75abf697634ed",   // 1.9.0 (CB0 128 bytes, instanced)
        "60e2041ed375cae126356c554e91a2349e3f82f89986e52ecc9c8d646fb7a396",   // 1.9.0 (CB0 128 bytes, instanced)
    };
#endif
    for(unsigned i=0;i<sizeof keys/sizeof *keys;i++)if(key_is(vertex,keys[i]))return 1;
    return 0;
}
int vr_labo_plain_mesh(const char *vertex) {
    /* This complete VS defines the UV/position mapping for several circular
       post passes (deferred composition, depth of field and tone mapping).
       Their fragments stay intact; changing only the last pass leaves a hole. */
#ifdef GAME_BOTW2
    /* BW2 NVN2: fullscreen post-pass VS (common/agl_technique_pfx/uking_pass_shader, 1.9.0 1f037afb). */
    static const char vs[] = "6567c551601f7e28de9b08f072e8173d8e1d690f115d4be89f794deab623076b";
#else
    static const char vs[] = "1f037afbe71a66f468ae9bb31a29e6198278c99957d7cec2642c69c49cb3c13d";
#endif
    return vertex && strlen(vertex)>=64 && !memcmp(vertex,vs,64) && (!vertex[64]||vertex[64]=='-');
}
