/* port_input.h - input_options.h's raw mouse and light-gun half, which this
 * driving game never uses. */
static void raw_release(void) { raw_held = remote_held = 0; g_buttons = 0; }
static int raw_install(void) { return 1; }
static void remote_mouse_drain(void) { }
static void remote_mouse_publish(void) { }
