/* No NFC reader in this panel-only probe. */
int runtime_amiibo_valid(const char *path) { (void)path; return 0; }
void runtime_amiibo_queue_set(const char *const *paths, size_t count) { (void)paths; (void)count; }
size_t runtime_amiibo_queue_next_index(void) { return 0; }
int runtime_amiibo_next(void) { return -1; }
void runtime_amiibo_remove(void) {}
int runtime_amiibo_present(void) { return 0; }
#ifndef FRONTEND_REAL_GAMEPAD
int runtime_gamepad_amiibo_button(void) { return -1; }
void runtime_gamepad_amiibo_button_set(int button) { (void)button; }
#endif
