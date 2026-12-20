/* nn::hid entry points called by Jamboree in addition to the common FullKey path. */
static int jamboree_activation(void) { return activation_mode; }
void hle_signal_system_event(void *event);
static void bind_style_event(const uint32_t *id, void *event, int clear) {
    if (!id || !event || (unsigned)clear > 1) runtime_fail("invalid Npad style event");
    hle_bind_system_event(event, clear);
    hle_signal_system_event(event);
}
static unsigned jamboree_colors(uint32_t *left, uint32_t *right, const uint32_t *id) {
    if (!left || !right || !id) runtime_fail("invalid Npad color arguments");
    left[0] = right[0] = 0x828282;
    left[1] = right[1] = 0x0f0f0f;
    return 0;
}

/* Apple Game Controller supplies no Joy-Con IR camera. The SDK probes each
   Npad on startup. Report Unconnected (libnx, switch/services/irs.h). */
static uint32_t jamboree_ir_handle(const uint32_t *id) {
    if (!id) runtime_fail("IR camera controller id");
    return *id == 32 ? 8u : *id;
}
static void jamboree_ir_inactive(const uint32_t *handle) { (void)handle; }
static unsigned jamboree_ir_status(const uint32_t *handle) { (void)handle; return 2; }

/* There is no system strap-guide applet for a Mac keyboard or FullKey pad. */
static void jamboree_strap_guide(void) {
    fprintf(stderr, "[jamboree] controller strap guide unavailable on macOS\n");
}
