// miniaudio 0.11.26 and stb_vorbis 1.22, both public domain. Decoding and playback only.
#define STB_VORBIS_HEADER_ONLY
#include "../vendor/stb_vorbis.c"
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_ENGINE
#define MA_NO_NODE_GRAPH
#define MA_NO_RESOURCE_MANAGER
#define MINIAUDIO_IMPLEMENTATION
#include "../vendor/miniaudio.h"
#undef STB_VORBIS_HEADER_ONLY
#include "../vendor/stb_vorbis.c"
