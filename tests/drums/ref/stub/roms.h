typedef struct { const uint8_t *data; uint32_t len, step; uint8_t idx0; } rom_t;
#define ROM_MACHINES 1
static const char *const ROM_NAME[1]={"X"}; static const char *const ROM_LABEL[1]={"X"}; static const rom_t ROM[1][V_COUNT];
