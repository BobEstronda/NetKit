#pragma once

#include "CoreMinimal.h"
#include "UObject/Object.h"
#include "NetKitTextureLoader.generated.h"

class UTexture2D;
class IImageWrapperModule;

// How a downloaded texture is decoded and set up.
UENUM(BlueprintType)
enum class ENetKitTextureKind : uint8
{
	// sRGB color (base color, albedo, UI images).
	Color,
	// Linear normal map. CompressionSettings = Normalmap.
	Normal,
	// Linear data (ORM, roughness, AO, masks). CompressionSettings = Masks.
	Linear,
};

struct FNetKitTextureLoaderConfig
{
	// Disk cache folder. Empty = Saved/NetKitTextureCache.
	FString DiskCacheDir;
	// Keeps the downloaded files on disk, by URL. Only right for URLs whose content never changes.
	bool bUseDiskCache = true;
	bool bGenerateMips = true;
	// Downscales above this size on the longest side (0 = no limit).
	int32 MaxResolution = 0;
	int32 MaxConcurrentDownloads = 3;
	// Downloads above this are cancelled mid-way.
	int64 MaxDownloadBytes = 256ll * 1024 * 1024;
	// Images larger than this (read from the header) are refused before decoding.
	int32 MaxDimension = 8192;
	// In-memory cache budget, least recently used goes first (0 = no limit).
	int64 MaxMemoryBytes = 2048ll * 1024 * 1024;
	float DownloadTimeoutSeconds = 300.f;
	// Allows http:// to any host (tests only).
	bool bAllowInsecure = false;
	// Extra headers on every download (e.g. a private CDN token).
	TMap<FString, FString> Headers;
};

/**
 * Downloads and decodes remote images (PNG, JPG, TGA, BMP, EXR...) into transient UTexture2D.
 * Does NOT apply them to any material: it only hands over the texture.
 *  - In-memory cache by URL with a memory budget, and optionally on disk.
 *  - Disk read, decoding, downscaling and mip generation off the game thread.
 *  - Concurrent download limit and priority.
 *  - Only https (or localhost), download size limit, and image size checked from the header before decoding.
 */
UCLASS(Transient)
class NETKIT_API UNetKitTextureLoader : public UObject
{
	GENERATED_BODY()

public:
	using FOnLoaded = TFunction<void(UTexture2D* /*Texture or nullptr*/)>;

	void SetConfig(const FNetKitTextureLoaderConfig& InConfig);
	const FNetKitTextureLoaderConfig& GetConfig() const { return Config; }

	// Requests a texture. The callback runs on the game thread (immediately, if already cached).
	void Load(const FString& Url, ENetKitTextureKind Kind, FOnLoaded OnLoaded, bool bHighPriority = false);

	UTexture2D* FindCached(const FString& Url, ENetKitTextureKind Kind) const;
	bool IsLoading(const FString& Url, ENetKitTextureKind Kind) const;

	// Removes a texture from the memory cache (it goes away once nothing else references it).
	void Unload(const FString& Url, ENetKitTextureKind Kind);

	// Releases all textures from memory (the disk cache stays).
	void ClearMemoryCache();

	int32 GetCachedCount() const { return Cache.Num(); }
	int32 GetPendingCount() const { return Requests.Num(); }
	// Approximate memory of the cached textures (every mip, uncompressed BGRA8).
	int64 GetCachedBytes() const { return CachedBytes; }

	FString GetDiskCacheDir() const;
	// Deletes the disk cache folder.
	void ClearDiskCache() const;
	// On a worker thread: deletes the least recently used cache files until the folder fits in MaxBytes,
	// plus temporary files left by an interrupted write.
	void PruneDiskCacheAsync(int64 MaxBytes) const;

private:
	struct FRequest
	{
		FString Url;
		ENetKitTextureKind Kind = ENetKitTextureKind::Color;
		TArray<FOnLoaded> Callbacks;
	};

	struct FDecoded
	{
		int32 Width = 0;
		int32 Height = 0;
		TArray<TArray64<uint8>> Mips;
		int64 TotalBytes() const;
	};

	struct FDecodeParams
	{
		ENetKitTextureKind Kind = ENetKitTextureKind::Color;
		bool bGenerateMips = true;
		int32 MaxResolution = 0;
		int32 MaxDimension = 8192;
	};

	struct FCacheInfo
	{
		int64 Bytes = 0;
		double LastUse = 0.0;
	};

	struct FEvicted
	{
		TWeakObjectPtr<UTexture2D> Texture;
		int64 Bytes = 0;
	};

	static FString MakeKey(const FString& Url, ENetKitTextureKind Kind);
	FString DiskPathFor(const FString& Url) const;
	static TSharedPtr<FDecoded> Decode(IImageWrapperModule& Module, const uint8* Data, int64 Size, const FDecodeParams& Params, const FString& Url);
	static void WriteCacheFile(TConstArrayView<uint8> Bytes, const FString& Path);
	static UTexture2D* CreateTexture(const FDecoded& Decoded, ENetKitTextureKind Kind, const FString& Url);

	FDecodeParams MakeParams(ENetKitTextureKind Kind) const;
	void PumpQueue();
	void StartRequest(const FString& Key);
	void Download(const FString& Key);
	void Finish(const FString& Key, TSharedPtr<FDecoded> Decoded);

	void AddToCache(const FString& Key, UTexture2D* Texture, int64 Bytes);
	void RemoveFromCache(const FString& Key);
	void EnforceMemoryBudget(const FString& KeepKey);
	// A texture evicted from the cache but still alive (in use by the scene) comes back instead of being loaded twice.
	UTexture2D* Reclaim(const FString& Key);

	FNetKitTextureLoaderConfig Config;

	UPROPERTY(Transient)
	TMap<FString, TObjectPtr<UTexture2D>> Cache;

	mutable TMap<FString, FCacheInfo> CacheInfo;
	TMap<FString, FEvicted> Evicted;
	int64 CachedBytes = 0;

	TMap<FString, FRequest> Requests;
	TArray<FString> Queue;
	int32 ActiveCount = 0;

	// Loaded once on the game thread; the workers only use the pointer.
	IImageWrapperModule* ImageWrapper = nullptr;
};
