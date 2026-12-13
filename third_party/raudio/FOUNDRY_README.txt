raylib 5.5 audio module (raudio.c, utils.c) and the headers and decoders it includes, copied unchanged from
raylib's src/ (zlib/libpng license, see LICENSE; the decoders in external/ carry their own public-domain / MIT-0
style notices). Foundry compiles it as C into foundry_audio; its API is declared in engine/compat/audio.hpp.
Configure with -DFOUNDRY_RAYLIB_DIR=<raylib/src> to build another copy instead.
