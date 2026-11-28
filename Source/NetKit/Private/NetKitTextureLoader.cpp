#include "NetKitTextureLoader.h"
#include "NetKitModule.h"
#include "NetKitUrlPolicy.h"
#include "Async/Async.h"
#include "Engine/Texture2D.h"
#include "TextureResource.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "IImageWrapper.h"
#include "IImageWrapperModule.h"
#include "ImageCore.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Modules/ModuleManager.h"
#include <atomic>

// =====================================================================================================================
// Disk cache
// =====================================================================================================================

void UNetKitTextureLoader::SetConfig(const FNetKitTextureLoaderConfig& InConfig)
{
	Config = InConfig;
	Config.MaxConcurrentDownloads = FMath::Max(1, Config.MaxConcurrentDownloads);
	Config.MaxDownloadBytes = FMath::Max<int64>(1, Config.MaxDownloadBytes);
	Config.MaxDimension = FMath::Clamp(Config.MaxDimension, 1, 16384);
	PumpQueue();
}

FString UNetKitTextureLoader::GetDiskCacheDir() const
{
	return Config.DiskCacheDir.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("NetKitTextureCache") : Config.DiskCacheDir;
}

void UNetKitTextureLoader::ClearDiskCache() const
{
	IFileManager::Get().DeleteDirectory(*GetDiskCacheDir(), false, true);
}

FString UNetKitTextureLoader::MakeKey(const FString& Url, ENetKitTextureKind Kind)
{
	return FString::Printf(TEXT("%d|%s"), (int32)Kind, *Url);
}

FString UNetKitTextureLoader::DiskPathFor(const FString& Url) const
{
	int32 QueryStart = INDEX_NONE;
	const FString NoQuery = Url.FindChar(TEXT('?'), QueryStart) ? Url.Left(QueryStart) : Url;
	FString Ext = FPaths::GetExtension(NoQuery).ToLower();

	// The extension comes from the server: only letters and digits reach the file name.
	bool bSafe = Ext.Len() > 0 && Ext.Len() <= 5;
	for (const TCHAR C : Ext)
	{
		bSafe &= FChar::IsAlnum(C);
	}
	if (!bSafe)
	{
		Ext = TEXT("bin");
	}
	return GetDiskCacheDir() / (FMD5::HashAnsiString(*Url) + TEXT(".") + Ext);
}

void UNetKitTextureLoader::WriteCacheFile(TConstArrayView<uint8> Bytes, const FString& Path)
{
	// Write to a temporary file and rename: a crash mid-write (or another instance sharing Saved/) never leaves a truncated file.
	IFileManager& FileManager = IFileManager::Get();
	FileManager.MakeDirectory(*FPaths::GetPath(Path), true);
	const FString Temp = FString::Printf(TEXT("%s.%s.tmp"), *Path, *FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (FFileHelper::SaveArrayToFile(Bytes, *Temp) && FileManager.Move(*Path, *Temp, true, true, false, true))
	{
		return;
	}
	FileManager.Delete(*Temp, false, true, true);
}

void UNetKitTextureLoader::PruneDiskCacheAsync(int64 MaxBytes) const
{
	const FString Dir = GetDiskCacheDir();
	Async(EAsyncExecution::ThreadPool, [Dir, MaxBytes]()
	{
		struct FEntry
		{
			FString Path;
			int64 Size = 0;
			FDateTime Time;
		};
		TArray<FEntry> Files;
		TArray<FString> StaleTemps;
		int64 Total = 0;
		const FDateTime StaleBefore = FDateTime::UtcNow() - FTimespan::FromHours(1);

		IFileManager& FileManager = IFileManager::Get();
		FileManager.IterateDirectoryStat(*Dir, [&](const TCHAR* Path, const FFileStatData& Stat)
		{
			if (Stat.bIsDirectory)
			{
				return true;
			}
			FString File(Path);
			if (File.EndsWith(TEXT(".tmp")))
			{
				// Younger temps may be a write in progress by another instance.
				if (Stat.ModificationTime < StaleBefore) StaleTemps.Add(MoveTemp(File));
				return true;
			}
			Total += Stat.FileSize;
			Files.Add({ MoveTemp(File), Stat.FileSize, Stat.ModificationTime });
			return true;
		});

		for (const FString& Temp : StaleTemps)
		{
			FileManager.Delete(*Temp, false, true, true);
		}
		if (Total <= MaxBytes)
		{
			return;
		}

		// A cache hit refreshes the file time, so the oldest time = the least recently used.
		Files.Sort([](const FEntry& A, const FEntry& B) { return A.Time < B.Time; });
		int32 Deleted = 0;
		for (const FEntry& Entry : Files)
		{
			if (Total <= MaxBytes) break;
			if (FileManager.Delete(*Entry.Path, false, true, true))
			{
				Total -= Entry.Size;
				++Deleted;
			}
		}
		UE_LOG(LogNetKit, Log, TEXT("Cache de texturas: %d arquivos antigos apagados (%.0f MB restantes)."), Deleted, Total / (1024.0 * 1024.0));
	});
}

// =====================================================================================================================
// Memory cache
// =====================================================================================================================

int64 UNetKitTextureLoader::FDecoded::TotalBytes() const
{
	int64 Bytes = 0;
	for (const TArray64<uint8>& Mip : Mips)
	{
		Bytes += Mip.Num();
	}
	return Bytes;
}

UTexture2D* UNetKitTextureLoader::FindCached(const FString& Url, ENetKitTextureKind Kind) const
{
	const FString Key = MakeKey(Url, Kind);
	if (const TObjectPtr<UTexture2D>* Found = Cache.Find(Key))
	{
		if (FCacheInfo* Info = CacheInfo.Find(Key))
		{
			Info->LastUse = FPlatformTime::Seconds();
		}
		return Found->Get();
	}
	const FEvicted* Old = Evicted.Find(Key);
	return Old ? Old->Texture.Get() : nullptr;
}

bool UNetKitTextureLoader::IsLoading(const FString& Url, ENetKitTextureKind Kind) const
{
	return Requests.Contains(MakeKey(Url, Kind));
}

void UNetKitTextureLoader::AddToCache(const FString& Key, UTexture2D* Texture, int64 Bytes)
{
	RemoveFromCache(Key);
	Cache.Add(Key, Texture);
	CacheInfo.Add(Key, FCacheInfo{ Bytes, FPlatformTime::Seconds() });
	CachedBytes += Bytes;
}

void UNetKitTextureLoader::RemoveFromCache(const FString& Key)
{
	FCacheInfo Info;
	if (CacheInfo.RemoveAndCopyValue(Key, Info))
	{
		CachedBytes -= Info.Bytes;
	}
	Cache.Remove(Key);
}

void UNetKitTextureLoader::EnforceMemoryBudget(const FString& KeepKey)
{
	const int64 Budget = Config.MaxMemoryBytes;
	for (auto It = Evicted.CreateIterator(); It; ++It)
	{
		if (!It.Value().Texture.IsValid()) It.RemoveCurrent();
	}
	if (Budget <= 0)
	{
		return;
	}

	while (CachedBytes > Budget && Cache.Num() > 1)
	{
		const FString* Oldest = nullptr;
		double OldestUse = TNumericLimits<double>::Max();
		for (const TPair<FString, FCacheInfo>& Pair : CacheInfo)
		{
			if (Pair.Value.LastUse < OldestUse && Pair.Key != KeepKey)
			{
				OldestUse = Pair.Value.LastUse;
				Oldest = &Pair.Key;
			}
		}
		if (!Oldest)
		{
			break;
		}
		const FString Key = *Oldest;
		FEvicted& Entry = Evicted.Add(Key);
		Entry.Texture = Cache.FindRef(Key);
		Entry.Bytes = CacheInfo.FindRef(Key).Bytes;
		RemoveFromCache(Key);
		UE_LOG(LogNetKit, Verbose, TEXT("Textura saiu do cache (orçamento de memória): %s"), *Key);
	}
}

UTexture2D* UNetKitTextureLoader::Reclaim(const FString& Key)
{
	FEvicted Old;
	if (!Evicted.RemoveAndCopyValue(Key, Old))
	{
		return nullptr;
	}
	UTexture2D* Texture = Old.Texture.Get();
	if (Texture)
	{
		AddToCache(Key, Texture, Old.Bytes);
		EnforceMemoryBudget(Key);
	}
	return Texture;
}

void UNetKitTextureLoader::Unload(const FString& Url, ENetKitTextureKind Kind)
{
	const FString Key = MakeKey(Url, Kind);
	RemoveFromCache(Key);
	Evicted.Remove(Key);
}

void UNetKitTextureLoader::ClearMemoryCache()
{
	Cache.Reset();
	CacheInfo.Reset();
	Evicted.Reset();
	CachedBytes = 0;
}

// =====================================================================================================================
// Requests
// =====================================================================================================================

void UNetKitTextureLoader::Load(const FString& Url, ENetKitTextureKind Kind, FOnLoaded OnLoaded, bool bHighPriority)
{
	if (Url.IsEmpty())
	{
		if (OnLoaded) OnLoaded(nullptr);
		return;
	}

	const FString Key = MakeKey(Url, Kind);
	if (const TObjectPtr<UTexture2D>* Found = Cache.Find(Key))
	{
		CacheInfo.FindOrAdd(Key).LastUse = FPlatformTime::Seconds();
		if (OnLoaded) OnLoaded(Found->Get());
		return;
	}
	if (UTexture2D* Alive = Reclaim(Key))
	{
		if (OnLoaded) OnLoaded(Alive);
		return;
	}

	if (FRequest* Existing = Requests.Find(Key))
	{
		if (OnLoaded) Existing->Callbacks.Add(MoveTemp(OnLoaded));
		// Bumps the priority of a request that is still queued.
		if (bHighPriority && Queue.Remove(Key) > 0)
		{
			Queue.Insert(Key, 0);
		}
		return;
	}

	if (!ImageWrapper)
	{
		ImageWrapper = &FModuleManager::LoadModuleChecked<IImageWrapperModule>(TEXT("ImageWrapper"));
	}

	FRequest& Req = Requests.Add(Key);
	Req.Url = Url;
	Req.Kind = Kind;
	if (OnLoaded) Req.Callbacks.Add(MoveTemp(OnLoaded));

	if (bHighPriority) Queue.Insert(Key, 0);
	else Queue.Add(Key);

	PumpQueue();
}

void UNetKitTextureLoader::PumpQueue()
{
	const int32 MaxActive = FMath::Max(1, Config.MaxConcurrentDownloads);
	while (ActiveCount < MaxActive && Queue.Num() > 0)
	{
		const FString Key = Queue[0];
		Queue.RemoveAt(0);
		if (Requests.Contains(Key))
		{
			++ActiveCount;
			StartRequest(Key);
		}
	}
}

UNetKitTextureLoader::FDecodeParams UNetKitTextureLoader::MakeParams(ENetKitTextureKind Kind) const
{
	FDecodeParams Params;
	Params.Kind = Kind;
	Params.bGenerateMips = Config.bGenerateMips;
	Params.MaxResolution = Config.MaxResolution;
	Params.MaxDimension = Config.MaxDimension;
	return Params;
}

void UNetKitTextureLoader::StartRequest(const FString& Key)
{
	const FRequest& Req = Requests.FindChecked(Key);
	if (Config.bUseDiskCache)
	{
		const FString Path = DiskPathFor(Req.Url);
		if (IFileManager::Get().FileExists(*Path))
		{
			// Read + decode in a single worker task.
			TWeakObjectPtr<UNetKitTextureLoader> WeakThis(this);
			Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Path, Url = Req.Url, Params = MakeParams(Req.Kind), Module = ImageWrapper]()
			{
				TSharedPtr<FDecoded> Decoded;
				TArray64<uint8> Bytes;
				if (FFileHelper::LoadFileToArray(Bytes, *Path))
				{
					Decoded = Decode(*Module, Bytes.GetData(), Bytes.Num(), Params, Url);
				}
				if (Decoded.IsValid())
				{
					// Marks it as recently used for PruneDiskCacheAsync.
					IFileManager::Get().SetTimeStamp(*Path, FDateTime::UtcNow());
				}
				else
				{
					// Corrupted or truncated file: delete it and fall back to the network instead of failing forever.
					UE_LOG(LogNetKit, Warning, TEXT("Textura: arquivo de cache inválido, baixando de novo: %s"), *Path);
					IFileManager::Get().Delete(*Path, false, true, true);
				}

				AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, Decoded]()
				{
					if (UNetKitTextureLoader* This = WeakThis.Get())
					{
						if (Decoded.IsValid()) This->Finish(Key, Decoded);
						else This->Download(Key);
					}
				});
			});
			return;
		}
	}
	Download(Key);
}

void UNetKitTextureLoader::Download(const FString& Key)
{
	const FRequest* Req = Requests.Find(Key);
	if (!Req)
	{
		Finish(Key, nullptr);
		return;
	}

	const FString Url = Req->Url;
	FString UrlError;
	if (!NetKit::CheckUrl(Url, NetKit::EUrlKind::Http, Config.bAllowInsecure, UrlError))
	{
		UE_LOG(LogNetKit, Warning, TEXT("Textura: %s"), *UrlError);
		Finish(Key, nullptr);
		return;
	}

	const uint64 MaxBytes = (uint64)Config.MaxDownloadBytes;
	const bool bWriteToDisk = Config.bUseDiskCache;
	const FString DiskPath = bWriteToDisk ? DiskPathFor(Url) : FString();
	const FDecodeParams Params = MakeParams(Req->Kind);

	const TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Http = FHttpModule::Get().CreateRequest();
	Http->SetURL(Url);
	Http->SetVerb(TEXT("GET"));
	Http->SetTimeout(Config.DownloadTimeoutSeconds);
	for (const TPair<FString, FString>& Header : Config.Headers)
	{
		Http->SetHeader(Header.Key, Header.Value);
	}

	// Cancels as soon as the body passes the limit, instead of holding hundreds of MB in memory first.
	const TSharedRef<std::atomic<bool>, ESPMode::ThreadSafe> bTooBig = MakeShared<std::atomic<bool>, ESPMode::ThreadSafe>(false);
	Http->OnRequestProgress64().BindLambda([bTooBig, MaxBytes](FHttpRequestPtr Request, uint64 /*BytesSent*/, uint64 BytesReceived)
	{
		if (BytesReceived > MaxBytes && !bTooBig->exchange(true) && Request.IsValid())
		{
			Request->CancelRequest();
		}
	});

	TWeakObjectPtr<UNetKitTextureLoader> WeakThis(this);
	Http->OnProcessRequestComplete().BindLambda(
		[WeakThis, Key, Url, DiskPath, Params, bWriteToDisk, bTooBig, MaxBytes, Module = ImageWrapper](FHttpRequestPtr, FHttpResponsePtr Response, bool bConnected)
		{
			UNetKitTextureLoader* This = WeakThis.Get();
			if (!This) return;

			const int32 Code = Response.IsValid() ? Response->GetResponseCode() : 0;
			if (bTooBig->load() || (Response.IsValid() && (uint64)Response->GetContent().Num() > MaxBytes))
			{
				UE_LOG(LogNetKit, Warning, TEXT("Textura: download cancelado, maior que %llu MB: %s"), MaxBytes / (1024ull * 1024ull), *Url);
				This->Finish(Key, nullptr);
				return;
			}
			if (!bConnected || !Response.IsValid() || Code < 200 || Code >= 300)
			{
				UE_LOG(LogNetKit, Warning, TEXT("Textura: falha ao baixar %s (HTTP %d)"), *Url, Code);
				This->Finish(Key, nullptr);
				return;
			}

			// The response keeps the bytes alive: the worker reads them directly, no 64 MB copy on the game thread.
			Async(EAsyncExecution::ThreadPool, [WeakThis, Key, Url, DiskPath, Params, bWriteToDisk, Module, Response]()
			{
				const TArray<uint8>& Bytes = Response->GetContent();
				const TSharedPtr<FDecoded> Decoded = Decode(*Module, Bytes.GetData(), Bytes.Num(), Params, Url);
				// Only files that decoded go to the disk cache.
				if (Decoded.IsValid() && bWriteToDisk)
				{
					WriteCacheFile(Bytes, DiskPath);
				}
				AsyncTask(ENamedThreads::GameThread, [WeakThis, Key, Decoded]()
				{
					if (UNetKitTextureLoader* This2 = WeakThis.Get())
					{
						This2->Finish(Key, Decoded);
					}
				});
			});
		});
	Http->ProcessRequest();
}

// =====================================================================================================================
// Decoding (worker thread)
// =====================================================================================================================

TSharedPtr<UNetKitTextureLoader::FDecoded> UNetKitTextureLoader::Decode(IImageWrapperModule& Module, const uint8* Data, int64 Size, const FDecodeParams& Params, const FString& Url)
{
	if (!Data || Size <= 0)
	{
		return nullptr;
	}

	const EImageFormat Format = Module.DetectImageFormat(Data, Size);
	const TSharedPtr<IImageWrapper> Wrapper = Format != EImageFormat::Invalid ? Module.CreateImageWrapper(Format) : nullptr;
	if (!Wrapper.IsValid() || !Wrapper->SetCompressed(Data, Size))
	{
		UE_LOG(LogNetKit, Warning, TEXT("Textura: formato não reconhecido %s"), *Url);
		return nullptr;
	}

	// The size comes from the header, before anything is allocated: a forged header can't ask for gigabytes.
	const int64 HeaderW = Wrapper->GetWidth();
	const int64 HeaderH = Wrapper->GetHeight();
	if (HeaderW <= 0 || HeaderH <= 0 || HeaderW > Params.MaxDimension || HeaderH > Params.MaxDimension)
	{
		UE_LOG(LogNetKit, Warning, TEXT("Textura: %lldx%lld fora do limite de %d px: %s"), HeaderW, HeaderH, Params.MaxDimension, *Url);
		return nullptr;
	}

	// IImageWrapper::GetRawImage is not exported by the engine; the module's DecompressImage does the same decode.
	FImage Image;
	if (!Module.DecompressImage(Data, Size, Image) || Image.SizeX <= 0 || Image.SizeY <= 0)
	{
		UE_LOG(LogNetKit, Warning, TEXT("Textura: não foi possível decodificar %s"), *Url);
		return nullptr;
	}

	// Color is sRGB. Normal and Linear are data: reinterpret as linear without converting the values.
	const EGammaSpace Gamma = (Params.Kind == ENetKitTextureKind::Color) ? EGammaSpace::sRGB : EGammaSpace::Linear;
	if (Image.Format == ERawImageFormat::BGRA8 || Image.Format == ERawImageFormat::G8)
	{
		Image.GammaSpace = Gamma;
	}
	if (Image.Format != ERawImageFormat::BGRA8)
	{
		Image.ChangeFormat(ERawImageFormat::BGRA8, Gamma);
	}
	Image.GammaSpace = Gamma;

	// Resolution limit (keeps the aspect ratio).
	if (Params.MaxResolution > 0 && FMath::Max(Image.SizeX, Image.SizeY) > Params.MaxResolution)
	{
		const float Scale = (float)Params.MaxResolution / (float)FMath::Max(Image.SizeX, Image.SizeY);
		const int32 NewW = FMath::Max(1, FMath::RoundToInt(Image.SizeX * Scale));
		const int32 NewH = FMath::Max(1, FMath::RoundToInt(Image.SizeY * Scale));
		FImage Resized;
		FImageCore::ResizeImageAllocDest(Image, Resized, NewW, NewH, ERawImageFormat::BGRA8, Gamma);
		Image = MoveTemp(Resized);
	}

	const TSharedPtr<FDecoded> Decoded = MakeShared<FDecoded>();
	Decoded->Width = Image.SizeX;
	Decoded->Height = Image.SizeY;
	Decoded->Mips.Reserve(Params.bGenerateMips ? 1 + FMath::FloorLog2(FMath::Max(Image.SizeX, Image.SizeY)) : 1);
	Decoded->Mips.Add(MoveTemp(Image.RawData));

	if (Params.bGenerateMips)
	{
		// Each level is resized from a view of the previous one and moved in: no copies of the 64 MB base level.
		int32 W = Decoded->Width;
		int32 H = Decoded->Height;
		while (W > 1 || H > 1)
		{
			const FImageView Source(Decoded->Mips.Last().GetData(), W, H, 1, ERawImageFormat::BGRA8, Gamma);
			W = FMath::Max(1, W / 2);
			H = FMath::Max(1, H / 2);
			FImage Next;
			FImageCore::ResizeImageAllocDest(Source, Next, W, H, ERawImageFormat::BGRA8, Gamma, FImageCore::EResizeImageFilter::Box);
			Decoded->Mips.Add(MoveTemp(Next.RawData));
		}
	}
	return Decoded;
}

// =====================================================================================================================
// Texture creation (game thread)
// =====================================================================================================================

UTexture2D* UNetKitTextureLoader::CreateTexture(const FDecoded& Decoded, ENetKitTextureKind Kind, const FString& Url)
{
	UTexture2D* Texture = UTexture2D::CreateTransient(Decoded.Width, Decoded.Height, PF_B8G8R8A8, NAME_None,
		TConstArrayView64<uint8>(Decoded.Mips[0].GetData(), Decoded.Mips[0].Num()));
	if (!Texture)
	{
		return nullptr;
	}

	FTexturePlatformData* PlatformData = Texture->GetPlatformData();
	int32 W = Decoded.Width;
	int32 H = Decoded.Height;
	for (int32 MipIndex = 1; MipIndex < Decoded.Mips.Num(); ++MipIndex)
	{
		W = FMath::Max(1, W / 2);
		H = FMath::Max(1, H / 2);
		FTexture2DMipMap* Mip = new FTexture2DMipMap(W, H, 1);
		PlatformData->Mips.Add(Mip);
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		void* Dest = Mip->BulkData.Realloc(Decoded.Mips[MipIndex].Num());
		FMemory::Memcpy(Dest, Decoded.Mips[MipIndex].GetData(), Decoded.Mips[MipIndex].Num());
		Mip->BulkData.Unlock();
	}

	Texture->NeverStream = true;
	Texture->AddressX = TA_Wrap;
	Texture->AddressY = TA_Wrap;
	Texture->Filter = Decoded.Mips.Num() > 1 ? TF_Trilinear : TF_Bilinear;
	switch (Kind)
	{
	case ENetKitTextureKind::Color:
		Texture->SRGB = true;
		Texture->CompressionSettings = TC_Default;
		break;
	case ENetKitTextureKind::Normal:
		Texture->SRGB = false;
		Texture->CompressionSettings = TC_Normalmap;
		break;
	default:
		Texture->SRGB = false;
		Texture->CompressionSettings = TC_Masks;
		break;
	}
	Texture->UpdateResource();

	UE_LOG(LogNetKit, Verbose, TEXT("Textura carregada %dx%d (%d mips): %s"), Decoded.Width, Decoded.Height, Decoded.Mips.Num(), *Url);
	return Texture;
}

void UNetKitTextureLoader::Finish(const FString& Key, TSharedPtr<FDecoded> Decoded)
{
	ActiveCount = FMath::Max(0, ActiveCount - 1);

	FRequest Req;
	if (!Requests.RemoveAndCopyValue(Key, Req))
	{
		PumpQueue();
		return;
	}

	UTexture2D* Texture = nullptr;
	if (Decoded.IsValid() && Decoded->Mips.Num() > 0)
	{
		Texture = CreateTexture(*Decoded, Req.Kind, Req.Url);
		if (Texture)
		{
			AddToCache(Key, Texture, Decoded->TotalBytes());
			EnforceMemoryBudget(Key);
		}
	}

	for (FOnLoaded& Callback : Req.Callbacks)
	{
		if (Callback) Callback(Texture);
	}

	PumpQueue();
}
