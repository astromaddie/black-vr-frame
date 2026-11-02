#include <input/xinput_xbox.h>

/* The focused OpenXR input hook is supplied by nv2a_vk_xr.c in the native
 * executable. Unit targets provide this unresolved pointer without importing
 * the runtime or substituting its host-pad fallback. */
DWORD (*xbox_input_get_hook)(DWORD dwPort, XBOX_INPUT_STATE *pState);
