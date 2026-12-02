#include "Cafe/HW/Latte/Core/LatteTextureDiskCacheASTC.h"
#include "Cemu/FileCache/FileCache.h"
#include "Cafe/CafeSystem.h"
#include "config/ActiveSettings.h"

#include <cstring>
#include <mutex>
#include <unordered_set>

namespace LatteASTCDiskCache
{
	namespace
	{
		// Bump when anything that changes the encoded bytes changes: the astcenc preset (FASTEST), block size (4x4),
		// the BC decoders or the RGBA8 conversion in LatteTextureLoaderASTC.h. A file with another stamp is replaced.
		constexpr uint32 kFormatVersion = 0x41535401;
		// Per title. A large game converts a few hundred MB of textures over a long session; past this nothing new is
		// added (what is already there keeps being used).
		constexpr uint64 kMaxBytesPerTitle = 512ull * 1024 * 1024;

		struct KeyHash
		{
			size_t operator()(const Key& k) const { return (size_t)(k.a ^ (k.b * 0x9E3779B97F4A7C15ull)); }
		};
		struct KeyEqual
		{
			bool operator()(const Key& x, const Key& y) const { return x.a == y.a && x.b == y.b; }
		};

		std::mutex s_mutex;
		bool s_opened = false;
		uint64 s_titleId = 0;
		FileCache* s_cache = nullptr;
		// The names in the file, so a miss costs a hash lookup instead of a scan of the file table.
		std::unordered_set<Key, KeyHash, KeyEqual> s_index;
		uint64 s_bytes = 0;
		bool s_full = false;

		// Under s_mutex. The cache of the running title, opened on first use and swapped when the title changes.
		FileCache* CurrentCache()
		{
			const uint64 title = CafeSystem::GetForegroundTitleId();
			if (s_opened && title == s_titleId)
				return s_cache;
			delete s_cache; // waits for its queued writes
			s_cache = nullptr;
			s_index.clear();
			s_bytes = 0;
			s_full = false;
			s_opened = true;
			s_titleId = title;
			if (title == 0)
				return nullptr;

			std::error_code ec;
			fs::create_directories(ActiveSettings::GetCachePath("textureCache"), ec);
			const fs::path path = ActiveSettings::GetCachePath("textureCache/{:016x}_astc4x4.bin", title);
			s_cache = FileCache::Open(path, true, kFormatVersion, true);
			if (!s_cache)
			{
				cemuLog_log(LogType::Force, "Converted texture cache: could not open the cache file; textures are converted every time");
				return nullptr;
			}
			s_cache->UseCompression(false); // ASTC does not shrink, and zlib would cost more than it saves
			s_cache->ForEachName([](uint64 name1, uint64 name2) { s_index.insert(Key{name1, name2}); });
			s_bytes = (uint64)fs::file_size(path, ec);
			if (ec)
				s_bytes = 0;
			s_full = s_bytes >= kMaxBytesPerTitle;
			cemuLog_log(LogType::Force, "Converted texture cache: {} textures, {} MB stored for this title{}", s_index.size(),
				s_bytes / (1024 * 1024), s_full ? " (full: nothing new is added)" : "");
			return s_cache;
		}
	}

	bool Lookup(const Key& key, uint8* out, size_t size)
	{
		std::lock_guard lock(s_mutex);
		FileCache* cache = CurrentCache();
		if (!cache || s_index.find(key) == s_index.end())
			return false;
		std::vector<uint8> data;
		if (!cache->GetFile(FileCache::FileName(key.a, key.b), data) || data.size() != size)
		{
			// gone or damaged (FileCache repairs or drops it): convert again, and store the fresh copy
			s_index.erase(key);
			return false;
		}
		std::memcpy(out, data.data(), size);
		return true;
	}

	void Store(const Key& key, const uint8* data, size_t size)
	{
		std::lock_guard lock(s_mutex);
		FileCache* cache = CurrentCache();
		if (!cache || s_full || s_index.find(key) != s_index.end())
			return;
		if (s_bytes + size > kMaxBytesPerTitle)
		{
			s_full = true;
			cemuLog_log(LogType::Force, "Converted texture cache: reached {} MB for this title; new textures are no longer stored", kMaxBytesPerTitle / (1024 * 1024));
			return;
		}
		cache->AddFileAsync(FileCache::FileName(key.a, key.b), data, (sint32)size); // copies the data
		s_index.insert(key);
		s_bytes += size + 32; // plus its file table entry
	}
}
