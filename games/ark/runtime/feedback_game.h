/* ARK: Survival Evolved controller feedback game hooks (shared/README.md): DualSense adaptive trigger bow
   resistance is Zelda-only, so ARK provides no-op trigger hooks while keeping FEEDBACK_KEEP_FIRST off. */
#ifndef ARK_FEEDBACK_GAME_H
#define ARK_FEEDBACK_GAME_H

#define FEEDBACK_KEEP_FIRST 0

int runtime_triggers_available(void) { return 0; }
int runtime_triggers_locked(void) { return 1; }
int runtime_triggers_choice(void) { return 0; }
void runtime_triggers_choose(int on) { (void)on; }
void runtime_triggers_release(void) {}

static void feedback_game_attach(GCController *c, const char *name) { (void)c; (void)name; }
static void feedback_game_detach(GCController *c) { (void)c; }

#endif
