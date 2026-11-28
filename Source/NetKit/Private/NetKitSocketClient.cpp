#include "NetKitSocketClient.h"
#include "NetKitModule.h"
#include "NetKitUrlPolicy.h"
#include "WebSocketsModule.h"
#include "IWebSocket.h"
#include "HAL/PlatformTime.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
	FNetKitError NotConnected()
	{
		return FNetKitError::Make(0, TEXT("not_connected"), TEXT("Sem conexão com o servidor de tempo real."));
	}

	FNetKitError TooManyRequests()
	{
		return FNetKitError::Make(429, TEXT("too_many_requests"), TEXT("Muitas mensagens aguardando resposta."));
	}

	FString FormatBytes(int32 Bytes)
	{
		constexpr int32 MB = 1024 * 1024;
		return Bytes % MB == 0 ? FString::Printf(TEXT("%d MB"), Bytes / MB) : FString::Printf(TEXT("%d KB"), Bytes / 1024);
	}
}

FNetKitSocketClient::FNetKitSocketClient()
{
}

FNetKitSocketClient::~FNetKitSocketClient()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::RemoveTicker(TickHandle);
	}
	CloseSocket(false);
}

void FNetKitSocketClient::EnsureTicker()
{
	if (!TickHandle.IsValid())
	{
		TWeakPtr<FNetKitSocketClient> WeakThis = AsShared();
		TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([WeakThis](float Dt)
		{
			const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin();
			return This.IsValid() ? This->Tick(Dt) : false;
		}), 0.25f);
	}
}

FNetKitError FNetKitSocketClient::Connect(const FString& InUrl)
{
	CloseSocket(false);
	FailAll(FNetKitError::Make(0, TEXT("connection_reset"), TEXT("A conexão foi reiniciada.")), false);

	Url = InUrl;
	bUserClosed = false;
	bReconnectBlocked = false;
	ReconnectAttempt = 0;
	EnsureTicker();

	if (Url.IsEmpty())
	{
		SetState(ENetKitSocketState::Disconnected);
		return FNetKitError::Make(0, TEXT("not_configured"), TEXT("Endereço do WebSocket vazio."));
	}

	FString Reason;
	if (!NetKit::CheckUrl(Url, NetKit::EUrlKind::WebSocket, bAllowInsecure, Reason))
	{
		UE_LOG(LogNetKit, Error, TEXT("WebSocket: %s"), *Reason);
		bReconnectBlocked = true;
		SetState(ENetKitSocketState::Disconnected);
		return FNetKitError::Make(0, TEXT("insecure_url"), Reason);
	}

	OpenSocket();
	return FNetKitError();
}

void FNetKitSocketClient::Disconnect()
{
	bUserClosed = true;
	CloseSocket(false);
	FailAll(FNetKitError::Make(0, TEXT("not_connected"), TEXT("Conexão encerrada.")), true);
	SetState(ENetKitSocketState::Disconnected);
}

void FNetKitSocketClient::OpenSocket()
{
	CloseSocket(false);

	UE_LOG(LogNetKit, Log, TEXT("WebSocket: conectando em %s"), *Url);
	Socket = FModuleManager::LoadModuleChecked<FWebSocketsModule>(TEXT("WebSockets")).CreateWebSocket(Url, Config.SubProtocol, Config.UpgradeHeaders);
	Socket->SetTextMessageMemoryLimit(Config.ReceiveMemoryLimitBytes);

	TWeakPtr<FNetKitSocketClient> WeakThis = AsShared();
	Socket->OnConnected().AddLambda([WeakThis]()
	{
		if (const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin()) This->HandleConnected();
	});
	Socket->OnConnectionError().AddLambda([WeakThis](const FString& Error)
	{
		if (const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin()) This->HandleConnectionError(Error);
	});
	Socket->OnClosed().AddLambda([WeakThis](int32 Code, const FString& Reason, bool bWasClean)
	{
		if (const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin()) This->HandleClosed(Code, Reason, bWasClean);
	});
	Socket->OnMessage().AddLambda([WeakThis](const FString& Message)
	{
		if (const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin()) This->HandleMessage(Message);
	});

	SetState(ReconnectAttempt > 0 ? ENetKitSocketState::Reconnecting : ENetKitSocketState::Connecting);
	Socket->Connect();
}

void FNetKitSocketClient::CloseSocket(bool bNotify)
{
	if (!Socket.IsValid())
	{
		return;
	}
	const TSharedPtr<IWebSocket> Old = Socket;
	Socket.Reset();
	if (!bNotify)
	{
		Old->OnConnected().Clear();
		Old->OnConnectionError().Clear();
		Old->OnClosed().Clear();
		Old->OnMessage().Clear();
	}
	if (Old->IsConnected())
	{
		Old->Close(1000, TEXT("client closing"));
	}
}

void FNetKitSocketClient::SetState(ENetKitSocketState NewState)
{
	if (State != NewState)
	{
		State = NewState;
		OnStateChanged.Broadcast(State);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Connection events
// ---------------------------------------------------------------------------------------------------------------------

void FNetKitSocketClient::HandleConnected()
{
	UE_LOG(LogNetKit, Log, TEXT("WebSocket: conectado."));
	LastHeartbeatTime = FPlatformTime::Seconds();

	if (Protocol.IsValid())
	{
		FString Method;
		TSharedPtr<FJsonValue> Data;
		if (Protocol->MakeHandshake(Method, Data))
		{
			SetState(ENetKitSocketState::Handshaking);
			OnOpened.Broadcast();
			SendProtocolHandshake(Method, Data);
		}
		else
		{
			MarkReady();
			OnOpened.Broadcast();
		}
		return;
	}

	if (Config.bRequireHandshake)
	{
		SetState(ENetKitSocketState::Handshaking);
		OnOpened.Broadcast();
	}
	else
	{
		MarkReady();
		OnOpened.Broadcast();
	}
}

void FNetKitSocketClient::HandleConnectionError(const FString& Error)
{
	UE_LOG(LogNetKit, Warning, TEXT("WebSocket: erro de conexão: %s"), *Error);
	Socket.Reset();
	FailAll(FNetKitError::Make(0, TEXT("network_error"), TEXT("Sem conexão com o servidor de tempo real.")), false);
	const bool bWillReconnect = Config.bAutoReconnect && !bUserClosed && !bReconnectBlocked;
	OnClosed.Broadcast(0, Error, bWillReconnect);
	if (bWillReconnect)
	{
		ScheduleReconnect();
	}
	else
	{
		SetState(ENetKitSocketState::Disconnected);
	}
}

void FNetKitSocketClient::HandleClosed(int32 Code, const FString& Reason, bool /*bWasClean*/)
{
	UE_LOG(LogNetKit, Log, TEXT("WebSocket: fechado (%d) %s"), Code, *Reason);
	if (Code == 1009)
	{
		UE_LOG(LogNetKit, Error, TEXT("WebSocket: o servidor fechou por mensagem grande demais (1009)."));
	}
	Socket.Reset();
	FailAll(FNetKitError::Make(0, TEXT("connection_lost"), TEXT("A conexão com o servidor de tempo real caiu.")), false);

	const bool bWillReconnect = Config.bAutoReconnect && !bUserClosed && !bReconnectBlocked;
	OnClosed.Broadcast(Code, Reason, bWillReconnect);
	if (bWillReconnect)
	{
		ScheduleReconnect();
	}
	else
	{
		SetState(ENetKitSocketState::Disconnected);
	}
}

void FNetKitSocketClient::ScheduleReconnect()
{
	if (ReconnectGuard && !ReconnectGuard())
	{
		// The guard usually stopped with its own error already.
		if (State != ENetKitSocketState::Disconnected)
		{
			Stop(FNetKitError::Make(0, TEXT("reconnect_cancelled"), TEXT("Reconexão cancelada.")));
		}
		return;
	}
	// Jitter: when the server restarts, every client would otherwise reconnect in the same instant.
	const float Base = FMath::Min(Config.MaxReconnectDelaySeconds, Config.ReconnectDelaySeconds * FMath::Pow(2.f, (float)FMath::Min(ReconnectAttempt, 10)));
	const float Delay = Base * FMath::FRandRange(0.8f, 1.2f);
	++ReconnectAttempt;
	NextReconnectTime = FPlatformTime::Seconds() + Delay;
	UE_LOG(LogNetKit, Log, TEXT("WebSocket: reconectando em %.1f s (tentativa %d)."), Delay, ReconnectAttempt);
	SetState(ENetKitSocketState::Reconnecting);
}

void FNetKitSocketClient::MarkReady()
{
	ReconnectAttempt = 0;
	SetState(ENetKitSocketState::Ready);
	FlushOutbox();
}

void FNetKitSocketClient::Reconnect()
{
	CloseSocket(false);
	FailAll(FNetKitError::Make(0, TEXT("connection_reset"), TEXT("A conexão foi reiniciada.")), false);
	if (bUserClosed || bReconnectBlocked)
	{
		SetState(ENetKitSocketState::Disconnected);
		return;
	}
	ScheduleReconnect();
}

void FNetKitSocketClient::Stop(const FNetKitError& Error)
{
	bReconnectBlocked = true;
	CloseSocket(false);
	FailAll(Error, true);
	SetState(ENetKitSocketState::Disconnected);
}

// ---------------------------------------------------------------------------------------------------------------------
// Messages
// ---------------------------------------------------------------------------------------------------------------------

void FNetKitSocketClient::HandleMessage(const FString& Message)
{
	if (Config.bLogTraffic)
	{
		UE_LOG(LogNetKit, Log, TEXT("WS <- %s"), *Message.Left(2048));
	}

	TSharedPtr<FJsonObject> Root;
	const TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Message);
	if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
	{
		UE_LOG(LogNetKit, Warning, TEXT("WebSocket: mensagem não é JSON: %s"), *Message.Left(256));
		OnNonJsonMessage.Broadcast(Message);
		return;
	}
	OnMessage.Broadcast(Root, Message);

	if (Protocol.IsValid())
	{
		RouteWithProtocol(Root);
	}
}

// ---------------------------------------------------------------------------------------------------------------------
// Protocol mode
// ---------------------------------------------------------------------------------------------------------------------

void FNetKitSocketClient::SetProtocol(TSharedPtr<INetKitSocketProtocol> InProtocol)
{
	Protocol = MoveTemp(InProtocol);
	ProtocolHeartbeat = Protocol.IsValid() ? Protocol->GetHeartbeatMessage() : FString();
}

bool FNetKitSocketClient::RespondsInOrder() const
{
	return Config.bResponsesInOrder || (Protocol.IsValid() && Protocol->RespondsInOrder());
}

void FNetKitSocketClient::RouteWithProtocol(const TSharedPtr<FJsonObject>& Root)
{
	const FNetKitIncoming Incoming = Protocol->Classify(Root);
	switch (Incoming.Kind)
	{
	case FNetKitIncoming::EKind::Response:
		if (!CompleteRequest(Incoming.Key, Root))
		{
			UE_LOG(LogNetKit, Verbose, TEXT("WebSocket: resposta '%s' sem pedido pendente."), *Incoming.Key);
			OnUnmatchedResponse.Broadcast(Incoming.Key, Root);
		}
		break;

	case FNetKitIncoming::EKind::ResponseToOldest:
		if (!CompleteOldest(Root))
		{
			OnUnmatchedResponse.Broadcast(Incoming.Key, Root);
		}
		break;

	case FNetKitIncoming::EKind::Event:
		OnEvent.Broadcast(Incoming.Key, Root);
		break;

	default:
		break;
	}
}

void FNetKitSocketClient::SendProtocolHandshake(const FString& Method, const TSharedPtr<FJsonValue>& Data)
{
	FString Key;
	const FString Payload = Protocol->EncodeRequest(Method, Data, NextSequence++, Key);
	const TSharedRef<INetKitSocketProtocol> Format = Protocol.ToSharedRef();

	TWeakPtr<FNetKitSocketClient> WeakThis = AsShared();
	// The handshake usually carries credentials: kept out of the traffic log.
	SendHandshake(Key, Payload, [WeakThis, Format, Method](const TSharedPtr<FJsonObject>& Message, const FNetKitError& NetError)
	{
		const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin();
		if (!This.IsValid()) return;

		TSharedPtr<FJsonValue> Result;
		FNetKitError Error = NetError;
		if (!Error.IsSet())
		{
			Error = Format->ParseResponse(Message, Result);
		}

		const ENetKitHandshakeAction Action = Format->OnHandshakeResult(Result, Error);
		if (Error.IsSet() && Error.Status != 0)
		{
			UE_LOG(LogNetKit, Warning, TEXT("WebSocket: %s recusado %s"), *Method, *Error.ToString());
		}

		switch (Action)
		{
		case ENetKitHandshakeAction::Ready:
			This->MarkReady();
			This->OnHandshakeSucceeded.Broadcast(Result.IsValid() ? Result : MakeShared<FJsonValueNull>());
			return;
		case ENetKitHandshakeAction::Stop:
			This->Stop(Error);
			break;
		case ENetKitHandshakeAction::Reconnect:
			This->Reconnect();
			break;
		default:
			break;
		}
		This->OnHandshakeFailed.Broadcast(Error, Action);
	}, /*bRedactLog*/ true);
}

void FNetKitSocketClient::Call(const FString& Method, const TSharedPtr<FJsonValue>& Data, FOnCall OnDone)
{
	if (!Protocol.IsValid())
	{
		if (OnDone) OnDone(nullptr, FNetKitError::Make(0, TEXT("no_protocol"), TEXT("Nenhum protocolo configurado no WebSocket.")));
		return;
	}

	FString Key;
	const FString Payload = Protocol->EncodeRequest(Method, Data, NextSequence++, Key);
	const TSharedRef<INetKitSocketProtocol> Format = Protocol.ToSharedRef();

	TWeakPtr<FNetKitSocketClient> WeakThis = AsShared();
	SendRequest(Key, Payload, [WeakThis, Format, Method, OnDone = MoveTemp(OnDone)](const TSharedPtr<FJsonObject>& Message, const FNetKitError& NetError)
	{
		if (NetError.IsSet())
		{
			if (OnDone) OnDone(nullptr, NetError);
			return;
		}

		TSharedPtr<FJsonValue> Result;
		const FNetKitError Error = Format->ParseResponse(Message, Result);
		if (!Error.IsSet())
		{
			if (OnDone) OnDone(Result.IsValid() ? Result : MakeShared<FJsonValueNull>(), FNetKitError());
			return;
		}

		UE_LOG(LogNetKit, Warning, TEXT("WebSocket: %s -> %s"), *Method, *Error.ToString());
		if (OnDone) OnDone(nullptr, Error);

		// Reconnecting with credentials the server just refused won't help.
		if (Format->IsAuthLost(Error))
		{
			if (const TSharedPtr<FNetKitSocketClient> This = WeakThis.Pin())
			{
				This->BlockReconnect();
				This->OnAuthLost.Broadcast(Error);
			}
		}
	});
}

bool FNetKitSocketClient::CompleteRequest(const FString& Key, const TSharedPtr<FJsonObject>& Message)
{
	const int32 Index = Pending.IndexOfByPredicate([&Key](const FPending& P) { return P.Key == Key; });
	if (Index == INDEX_NONE)
	{
		return false;
	}
	if (Index > 0 && RespondsInOrder())
	{
		UE_LOG(LogNetKit, Warning, TEXT("WebSocket: resposta '%s' fora de ordem (posição %d na fila)."), *Key, Index);
	}
	Resolve(Index, Message);
	return true;
}

bool FNetKitSocketClient::CompleteOldest(const TSharedPtr<FJsonObject>& Message)
{
	if (Pending.Num() == 0)
	{
		return false;
	}
	Resolve(0, Message);
	return true;
}

void FNetKitSocketClient::Resolve(int32 Index, const TSharedPtr<FJsonObject>& Message)
{
	FPending Entry = MoveTemp(Pending[Index]);
	Pending.RemoveAt(Index);

	// A slot on the server is free: send what was waiting for it.
	if (State == ENetKitSocketState::Ready)
	{
		FlushOutbox();
	}
	if (Entry.Callback)
	{
		Entry.Callback(Message, FNetKitError());
	}
}

bool FNetKitSocketClient::CheckSize(const FString& Payload) const
{
	// A UTF-16 unit is at most 3 UTF-8 bytes, so the exact count is only needed for big messages.
	const int32 MaxBytes = Config.MaxMessageBytes;
	return MaxBytes <= 0 || (int64)Payload.Len() * 3 <= (int64)MaxBytes || FTCHARToUTF8(*Payload).Length() <= MaxBytes;
}

void FNetKitSocketClient::SendRequest(const FString& Key, const FString& Payload, FOnResponse OnResponse)
{
	if (!CheckSize(Payload))
	{
		if (OnResponse) OnResponse(nullptr, FNetKitError::Make(400, TEXT("payload_too_large"),
			FString::Printf(TEXT("Mensagem maior que %s."), *FormatBytes(Config.MaxMessageBytes))));
		return;
	}

	FOutgoing Msg;
	Msg.Key = Key;
	Msg.Payload = Payload;
	Msg.Callback = MoveTemp(OnResponse);

	auto Enqueue = [this](FOutgoing&& InMsg)
	{
		if (Outbox.Num() >= Config.MaxQueuedRequests)
		{
			if (InMsg.Callback) InMsg.Callback(nullptr, TooManyRequests());
			return;
		}
		Outbox.Add(MoveTemp(InMsg));
	};

	switch (State)
	{
	case ENetKitSocketState::Ready:
		// Keeps the order: while something is waiting, new messages go behind it.
		if (Outbox.Num() > 0 || Pending.Num() >= Config.MaxPendingRequests)
		{
			Enqueue(MoveTemp(Msg));
		}
		else
		{
			Transmit(MoveTemp(Msg));
		}
		break;

	case ENetKitSocketState::Connecting:
	case ENetKitSocketState::Handshaking:
	case ENetKitSocketState::Reconnecting:
		Enqueue(MoveTemp(Msg));
		break;

	default:
		if (Msg.Callback) Msg.Callback(nullptr, NotConnected());
		break;
	}
}

void FNetKitSocketClient::SendHandshake(const FString& Key, const FString& Payload, FOnResponse OnResponse, bool bRedactLog)
{
	FOutgoing Msg;
	Msg.Key = Key;
	Msg.Payload = Payload;
	Msg.Callback = MoveTemp(OnResponse);
	Msg.bRedactLog = bRedactLog;
	Transmit(MoveTemp(Msg));
}

bool FNetKitSocketClient::SendRaw(const FString& Payload)
{
	if (!Socket.IsValid() || !Socket->IsConnected() || !CheckSize(Payload))
	{
		return false;
	}
	if (Config.bLogTraffic)
	{
		UE_LOG(LogNetKit, Log, TEXT("WS -> %s"), *Payload.Left(2048));
	}
	Socket->Send(Payload);
	return true;
}

void FNetKitSocketClient::Transmit(FOutgoing&& Msg)
{
	if (!Socket.IsValid() || !Socket->IsConnected())
	{
		if (Msg.Callback) Msg.Callback(nullptr, NotConnected());
		return;
	}
	if (Pending.Num() >= Config.MaxPendingRequests)
	{
		if (Msg.Callback) Msg.Callback(nullptr, TooManyRequests());
		return;
	}

	if (Config.bLogTraffic)
	{
		if (Msg.bRedactLog)
		{
			UE_LOG(LogNetKit, Log, TEXT("WS -> (%s, conteúdo oculto)"), *Msg.Key);
		}
		else
		{
			UE_LOG(LogNetKit, Log, TEXT("WS -> %s"), *Msg.Payload.Left(2048));
		}
	}

	FPending Entry;
	Entry.Key = Msg.Key;
	Entry.Callback = MoveTemp(Msg.Callback);
	Entry.SentAt = FPlatformTime::Seconds();
	Pending.Add(MoveTemp(Entry));

	Socket->Send(Msg.Payload);
}

void FNetKitSocketClient::FlushOutbox()
{
	// Only as many as the server accepts in flight; the rest leaves as responses arrive.
	int32 Count = 0;
	while (Count < Outbox.Num() && Pending.Num() < Config.MaxPendingRequests && Socket.IsValid() && Socket->IsConnected())
	{
		Transmit(MoveTemp(Outbox[Count]));
		++Count;
	}
	if (Count > 0)
	{
		Outbox.RemoveAt(0, Count);
	}
}

void FNetKitSocketClient::FailAll(const FNetKitError& Error, bool bIncludeOutbox)
{
	TArray<FPending> Failed = MoveTemp(Pending);
	Pending.Reset();
	for (FPending& P : Failed)
	{
		if (P.Callback) P.Callback(nullptr, Error);
	}

	if (bIncludeOutbox)
	{
		TArray<FOutgoing> Dropped = MoveTemp(Outbox);
		Outbox.Reset();
		for (FOutgoing& M : Dropped)
		{
			if (M.Callback) M.Callback(nullptr, Error);
		}
	}
}

bool FNetKitSocketClient::Tick(float /*DeltaTime*/)
{
	const double Now = FPlatformTime::Seconds();

	if (State == ENetKitSocketState::Reconnecting && !Socket.IsValid() && Now >= NextReconnectTime && !bUserClosed)
	{
		OpenSocket();
	}

	// The config wins over the protocol's heartbeat.
	const FString& Heartbeat = Config.HeartbeatMessage.IsEmpty() ? ProtocolHeartbeat : Config.HeartbeatMessage;
	if (Socket.IsValid() && Socket->IsConnected() && !Heartbeat.IsEmpty() && Config.HeartbeatIntervalSeconds > 0.f)
	{
		if (Now - LastHeartbeatTime >= Config.HeartbeatIntervalSeconds)
		{
			LastHeartbeatTime = Now;
			Socket->Send(Heartbeat);
		}
	}

	// Local safety net: servers usually answer with their own timeout first.
	while (Pending.Num() > 0 && Now - Pending[0].SentAt > Config.RequestTimeoutSeconds)
	{
		FPending Entry = MoveTemp(Pending[0]);
		Pending.RemoveAt(0);
		UE_LOG(LogNetKit, Warning, TEXT("WebSocket: '%s' sem resposta em %.0f s."), *Entry.Key, Config.RequestTimeoutSeconds);
		if (Entry.Callback) Entry.Callback(nullptr, FNetKitError::Make(0, TEXT("timeout"), TEXT("O servidor não respondeu a tempo.")));
	}

	return true;
}
