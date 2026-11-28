#include "NetKitConnection.h"
#include "NetKitModule.h"
#include "NetKitConnectionProfile.h"
#include "NetKitHttpClient.h"
#include "NetKitSocketClient.h"
#include "NetKitSocketProtocolBase.h"
#include "NetKitAuth.h"
#include "NetKitEnvelope.h"
#include "NetKitJsonObject.h"
#include "NetKitJson.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/Base64.h"

namespace
{
	// The auth of a connection: reads the current Bearer/Basic/key state of the connection at Apply time.
	class FConnectionAuth : public INetKitAuth
	{
	public:
		ENetKitAuthType Type = ENetKitAuthType::None;
		FString Name;
		FString Key;
		FString BasicHeader;
		TSharedPtr<FNetKitBearerAuth> Bearer;

		virtual void Apply(FNetKitHttpRequest& Request) const override
		{
			switch (Type)
			{
			case ENetKitAuthType::Bearer:
				if (Bearer.IsValid()) Bearer->Apply(Request);
				break;
			case ENetKitAuthType::ApiKeyHeader:
			case ENetKitAuthType::ApiKeyQuery:
				if (!Key.IsEmpty()) FNetKitApiKeyAuth(Name, Key, Type == ENetKitAuthType::ApiKeyQuery).Apply(Request);
				break;
			case ENetKitAuthType::Basic:
				if (!BasicHeader.IsEmpty()) Request.Headers.Add(TEXT("Authorization"), BasicHeader);
				break;
			default:
				break;
			}
		}
	};
}

// =====================================================================================================================
// Setup
// =====================================================================================================================

UNetKitConnection* UNetKitConnection::CreateNetKitConnection(UObject* Owner, UNetKitConnectionProfile* InProfile)
{
	UNetKitConnection* Connection = NewObject<UNetKitConnection>(Owner ? Owner : GetTransientPackage());
	Connection->ApplyProfile(InProfile);
	return Connection;
}

void UNetKitConnection::EnsureClients()
{
	if (!Http.IsValid())
	{
		Http = MakeShared<FNetKitHttpClient>();
		Bearer = MakeShared<FNetKitBearerAuth>();
	}
	if (!Socket.IsValid())
	{
		Socket = MakeShared<FNetKitSocketClient>();
		BindSocket();
	}
}

void UNetKitConnection::ApplyProfile(UNetKitConnectionProfile* InProfile)
{
	EnsureClients();
	Profile = InProfile;
	if (!Profile)
	{
		UE_LOG(LogNetKit, Warning, TEXT("NetKit Connection sem perfil."));
		return;
	}

	// ---- HTTP ----
	Http->SetAllowInsecure(Profile->bAllowInsecureConnections);
	Http->SetBaseUrl(Profile->BaseUrl);
	Http->SetTimeout(Profile->TimeoutSeconds);
	Http->SetMaxRetries(Profile->MaxRetries);
	for (const TPair<FString, FString>& Header : Profile->DefaultHeaders)
	{
		Http->SetDefaultHeader(Header.Key, Header.Value);
	}
	if (Profile->ResponseFormat == ENetKitEnvelopeType::DataError)
	{
		const TSharedRef<FNetKitDataErrorEnvelope> Envelope = MakeShared<FNetKitDataErrorEnvelope>();
		Envelope->DataField = Profile->DataField;
		Envelope->ErrorField = Profile->ErrorField;
		Http->SetEnvelope(Envelope);
	}
	else
	{
		Http->SetEnvelope(nullptr);
	}
	ApplyAuth();

	// ---- WebSocket ----
	FNetKitSocketClient::FConfig Config;
	Config.HeartbeatMessage = Profile->HeartbeatMessage;
	Config.HeartbeatIntervalSeconds = Profile->HeartbeatIntervalSeconds;
	Config.bAutoReconnect = Profile->bAutoReconnect;
	Config.ReconnectDelaySeconds = Profile->ReconnectDelaySeconds;
	Config.MaxReconnectDelaySeconds = Profile->MaxReconnectDelaySeconds;
	Config.RequestTimeoutSeconds = Profile->RequestTimeoutSeconds;
	Config.MaxPendingRequests = Profile->MaxPendingRequests;
	Config.MaxQueuedRequests = Profile->MaxQueuedRequests;
	Config.MaxMessageBytes = Profile->MaxMessageKB * 1024;
	Config.bRequireHandshake = false;
	Config.bLogTraffic = Profile->bLogTraffic;
	Socket->SetConfig(Config);
	Socket->SetAllowInsecure(Profile->bAllowInsecureConnections);

	CustomProtocolObject = nullptr;
	switch (Profile->Protocol)
	{
	case ENetKitSocketProtocolType::JsonRpc:
		Socket->SetProtocol(MakeShared<FNetKitJsonRpcProtocol>());
		break;
	case ENetKitSocketProtocolType::Custom:
		if (Profile->CustomProtocol)
		{
			CustomProtocolObject = NewObject<UNetKitSocketProtocol>(this, Profile->CustomProtocol);
			CustomProtocolObject->Token = Token;
			Socket->SetProtocol(MakeShared<FNetKitBlueprintProtocol>(CustomProtocolObject));
		}
		else
		{
			UE_LOG(LogNetKit, Warning, TEXT("Perfil %s: Protocol = Custom sem Custom Protocol."), *Profile->GetName());
			Socket->SetProtocol(nullptr);
		}
		break;
	default:
		Socket->SetProtocol(nullptr);
		break;
	}
}

void UNetKitConnection::ApplyAuth()
{
	if (!Http.IsValid())
	{
		return;
	}
	const TSharedRef<FConnectionAuth> Auth = MakeShared<FConnectionAuth>();
	Auth->Type = Profile ? Profile->AuthType : ENetKitAuthType::None;
	Auth->Name = Profile ? Profile->AuthName : FString();
	Auth->Key = !RuntimeApiKey.IsEmpty() ? RuntimeApiKey : (Profile ? Profile->ApiKey : FString());
	Auth->BasicHeader = BasicHeader;
	Auth->Bearer = Bearer;
	Http->SetAuth(Auth);
}

void UNetKitConnection::SetToken(const FString& InToken)
{
	EnsureClients();
	Token = InToken;
	Bearer->SetToken(InToken);
	if (CustomProtocolObject)
	{
		CustomProtocolObject->Token = InToken;
	}
}

bool UNetKitConnection::HasToken() const
{
	return !Token.IsEmpty();
}

void UNetKitConnection::SetBasicCredentials(const FString& User, const FString& Password)
{
	// Only the encoded header is kept; the password itself is not stored.
	const FTCHARToUTF8 Utf8(*(User + TEXT(":") + Password));
	BasicHeader = TEXT("Basic ") + FBase64::Encode(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length());
	ApplyAuth();
}

void UNetKitConnection::SetApiKey(const FString& Key)
{
	RuntimeApiKey = Key;
	ApplyAuth();
}

void UNetKitConnection::SetBaseUrl(const FString& Url)
{
	EnsureClients();
	Http->SetBaseUrl(Url);
}

FString UNetKitConnection::GetBaseUrl() const
{
	return Http.IsValid() ? Http->GetBaseUrl() : FString();
}

// =====================================================================================================================
// WebSocket
// =====================================================================================================================

bool UNetKitConnection::ConnectSocket(FNetKitError& Error, const FString& Url)
{
	EnsureClients();
	const FString Target = !Url.IsEmpty() ? Url : (Profile ? Profile->WebSocketUrl : FString());

	if (Profile && Profile->bSendTokenOnConnect)
	{
		FNetKitSocketClient::FConfig Config = Socket->GetConfig();
		Config.UpgradeHeaders.Remove(TEXT("Authorization"));
		if (!Token.IsEmpty())
		{
			Config.UpgradeHeaders.Add(TEXT("Authorization"), TEXT("Bearer ") + Token);
		}
		Socket->SetConfig(Config);
	}

	Error = Socket->Connect(Target);
	return !Error.IsSet();
}

void UNetKitConnection::DisconnectSocket()
{
	if (Socket.IsValid())
	{
		Socket->Disconnect();
	}
}

ENetKitSocketState UNetKitConnection::GetSocketState() const
{
	return Socket.IsValid() ? Socket->GetState() : ENetKitSocketState::Disconnected;
}

bool UNetKitConnection::IsSocketReady() const
{
	return Socket.IsValid() && Socket->IsReady();
}

bool UNetKitConnection::SendSocketMessage(UNetKitJson* Message)
{
	return Socket.IsValid() && Message && Socket->SendRaw(Message->ToJsonString());
}

void UNetKitConnection::BindSocket()
{
	// Weak bindings: the socket may outlive this object for a moment during destruction.
	Socket->OnStateChanged.AddWeakLambda(this, [this](ENetKitSocketState State) { OnSocketStateChanged.Broadcast(State); });
	Socket->OnMessage.AddWeakLambda(this, [this](const TSharedPtr<FJsonObject>& Message, const FString&)
	{
		if (OnSocketMessage.IsBound()) OnSocketMessage.Broadcast(UNetKitJson::Wrap(MakeShared<FJsonValueObject>(Message)));
	});
	Socket->OnEvent.AddWeakLambda(this, [this](const FString& Name, const TSharedPtr<FJsonObject>& Message)
	{
		OnSocketEvent.Broadcast(Name, UNetKitJson::Wrap(MakeShared<FJsonValueObject>(Message)));
	});
	Socket->OnClosed.AddWeakLambda(this, [this](int32 Code, const FString& Reason, bool bWillReconnect) { OnSocketClosed.Broadcast(Code, Reason, bWillReconnect); });
	Socket->OnHandshakeSucceeded.AddWeakLambda(this, [this](const TSharedPtr<FJsonValue>& Data) { OnHandshakeSucceeded.Broadcast(UNetKitJson::Wrap(Data)); });
	Socket->OnHandshakeFailed.AddWeakLambda(this, [this](const FNetKitError& Error, ENetKitHandshakeAction) { OnHandshakeFailed.Broadcast(Error); });
	Socket->OnAuthLost.AddWeakLambda(this, [this](const FNetKitError& Error) { OnAuthLost.Broadcast(Error); });
}

void UNetKitConnection::UnbindSocket()
{
	if (!Socket.IsValid())
	{
		return;
	}
	Socket->OnStateChanged.RemoveAll(this);
	Socket->OnMessage.RemoveAll(this);
	Socket->OnEvent.RemoveAll(this);
	Socket->OnClosed.RemoveAll(this);
	Socket->OnHandshakeSucceeded.RemoveAll(this);
	Socket->OnHandshakeFailed.RemoveAll(this);
	Socket->OnAuthLost.RemoveAll(this);
}

void UNetKitConnection::BeginDestroy()
{
	// During garbage collection: no Disconnect, which would fail the pending requests and run Blueprint events now.
	// Releasing the client closes the socket without callbacks.
	UnbindSocket();
	Socket.Reset();
	Http.Reset();
	Super::BeginDestroy();
}

// =====================================================================================================================
// Subsystem
// =====================================================================================================================

UNetKitConnection* UNetKitSubsystem::GetNetKitConnection(const UObject* WorldContextObject, UNetKitConnectionProfile* InProfile)
{
	const UWorld* World = GEngine ? GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::ReturnNull) : nullptr;
	const UGameInstance* GameInstance = World ? World->GetGameInstance() : nullptr;
	UNetKitSubsystem* Subsystem = GameInstance ? GameInstance->GetSubsystem<UNetKitSubsystem>() : nullptr;
	if (!Subsystem)
	{
		// No game instance (e.g. an Editor Utility Widget): a connection of its own.
		UE_LOG(LogNetKit, Log, TEXT("Get NetKit Connection sem Game Instance: criando uma conexão própria."));
		return UNetKitConnection::CreateNetKitConnection(const_cast<UObject*>(WorldContextObject), InProfile);
	}
	return Subsystem->GetConnection(InProfile);
}

UNetKitConnection* UNetKitSubsystem::GetConnection(UNetKitConnectionProfile* InProfile)
{
	if (!InProfile)
	{
		return nullptr;
	}
	if (const TObjectPtr<UNetKitConnection>* Found = Connections.Find(InProfile))
	{
		return *Found;
	}
	UNetKitConnection* Connection = UNetKitConnection::CreateNetKitConnection(this, InProfile);
	Connections.Add(InProfile, Connection);
	return Connection;
}

void UNetKitSubsystem::Deinitialize()
{
	for (const TPair<TObjectPtr<UNetKitConnectionProfile>, TObjectPtr<UNetKitConnection>>& Pair : Connections)
	{
		if (Pair.Value)
		{
			Pair.Value->DisconnectSocket();
		}
	}
	Connections.Reset();
	Super::Deinitialize();
}
