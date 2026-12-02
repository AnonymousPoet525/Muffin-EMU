#pragma once

// Converted-texture cache. On a GPU without BC texture support (Apple A13 and older) every BC texture is decoded and
// re-encoded to ASTC 4x4 before it can be used, which costs tens of milliseconds per large texture on the Latte
// thread, every time the texture is loaded, in every session. The encoded result depends only on the BC data, the
// size, the format and the encoder settings, so it is kept on disk per title and reused: a texture is converted once.
//
// Keys are a content hash of the source blocks (see astcSourceKey in LatteTextureLoaderASTC.h). The file is a
// FileCache stamped with the encoder version, replaced when the stamp changes, and capped in size per title.
namespace LatteASTCDiskCache
{
	struct Key
	{
		uint64 a;
		uint64 b;
	};

	// Copies the stored encoding into out and returns true if this exact source was converted before.
	bool Lookup(const Key& key, uint8* out, size_t size);
	// Saves an encoding (written in the background). Ignored once the title's cache is full.
	void Store(const Key& key, const uint8* data, size_t size);
}
