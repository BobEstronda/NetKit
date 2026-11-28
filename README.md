# NetKit — núcleo genérico de comunicação (UE 5.8)

Transporte que não conhece nenhum servidor específico. O que muda de um servidor para outro é uma peça trocável:

| Peça | Para quê | Prontas |
|---|---|---|
| `INetKitAuth` | como o pedido HTTP é assinado, e como renovar num 401 | `FNetKitBearerAuth` (com refresh opcional), `FNetKitApiKeyAuth`, `FNetKitBasicAuth` |
| `INetKitEnvelope` | onde estão os dados e o erro na resposta HTTP | `FNetKitJsonEnvelope` (REST puro), `FNetKitDataErrorEnvelope` (`{data}/{error}`) |
| `INetKitSocketProtocol` | formato das mensagens do WebSocket, handshake e como casar respostas | `FNetKitJsonRpcProtocol` (JSON-RPC 2.0); a Rocco tem o `FRoccoSocketProtocol` |

O plugin `RoccoViewerAPI` é um exemplo completo: Bearer + `{data}/{error}` no HTTP e um protocolo próprio no socket.

Funciona em C++ e em Blueprint (seção abaixo).

**Guia completo, passo a passo, com receitas e tabela de erros: [Docs/GuiaDeUso.md](Docs/GuiaDeUso.md).**

## Blueprint

1. **Perfil**: Content Browser > Miscellaneous > Data Asset > `NetKitConnectionProfile`. Preencha no Details:
   - **HTTP**: Base Url, headers padrão, timeout, novas tentativas e Response Format (`Json` ou `DataError` = `{data}/{error}`).
   - **Autenticação**: None, Bearer, Api Key (header ou query) ou Basic.
   - **WebSocket**: endereço, Protocol (`None`, `JsonRpc` ou `Custom`), heartbeat, reconexão e limites.
   - **Segurança**: Allow Insecure Connections (só para testes).
2. **Conexão**: `Get NetKit Connection (Profile)` devolve uma conexão compartilhada por perfil no jogo. `Create NetKit Connection`
   cria uma só sua; é o caminho em Editor Utility Widgets, que não têm Game Instance.
3. **Credenciais**: `Set Token`, `Set Basic Credentials` e `Set Api Key` só valem em tempo de execução e nunca ficam no asset.
   Uma chave digitada no perfil vai junto no jogo empacotado e pode ser extraída.

```
Event BeginPlay
 └─ Get NetKit Connection (Perfil_Loja) ─→ Set Token (token)
     └─ NetKit HTTP Request (GET, "/items/42")
          ├─ On Success (Data, Status, Body) ─→ JSON To Struct (Data → S_Item) ─→ ...
          └─ On Failure (Data, Status, Body, Error) ─→ Print Error.Message
```

- **JSON**: `Parse JSON`, `Make JSON Object/Array/...`, `Get String/Number/Integer/Bool Field`, `Get Field`, `Get Items`,
  `Set ... Field`, `Add Item`, `To JSON String`.
- **`JSON To Struct`** preenche qualquer struct, de C++ ou de Blueprint, pelo nome dos campos e sem diferenciar maiúsculas.
  Campos ausentes ficam com o valor padrão; arrays, structs dentro de structs e enums (pelo nome) funcionam.
- **`Struct To JSON`** faz o caminho inverso, para montar o corpo de um POST. Os nomes saem com a inicial minúscula
  (`ProductId` → `productId`).
- **WebSocket**:
  - `Connect Socket` abre a conexão.
  - O nó `NetKit Socket Call (Método, Dados)` espera a resposta; antes de o socket ficar pronto, ele aguarda na fila.
  - Eventos: `On Socket Event`, `On Socket Message` (todas as mensagens), `On Socket State Changed`, `On Socket Closed`,
    `On Handshake Succeeded/Failed` e `On Auth Lost`.
  - Sem protocolo, use `Send Socket Message` e `On Socket Message`.
- **Protocolo em Blueprint**: crie uma classe filha de `NetKitSocketProtocol` e escolha-a no perfil (Protocol = Custom).
  - O padrão já entende `{type, data}` com respostas casadas por `type`. Sobrescreva só o que for diferente:
    `Encode Request`, `Classify`, `Parse Response`, `Make Handshake`, `Get Heartbeat Message`, `Responds In Order`.
  - A variável `Token` tem o que foi passado em `Set Token`, para usar no handshake.

Desempenho: cada valor JSON em Blueprint é um objeto. Isso é tranquilo para tráfego de aplicação (telas, cliques,
comandos); para dezenas de mensagens por segundo, use C++.

| Classe | O que faz |
|---|---|
| `FNetKitHttpClient` | HTTP com URL base, headers padrão, timeout, novas tentativas (só idempotentes, em 0/429/502/503/504, respeitando `Retry-After`) e refresh de credencial num 401. `Send` (cru), `SendJson` (pelo envelope), `SendStruct<T>` (direto para USTRUCT). |
| `FNetKitSocketClient` | WebSocket JSON: reconexão com espera crescente e variação aleatória, heartbeat, pedidos/respostas com timeout, fila com controle de vazão, limite de tamanho. Com protocolo: `Call(Método, Dados)` e eventos. |
| `UNetKitTextureLoader` | Baixa e decodifica imagens em `UTexture2D` fora do game thread; fila com prioridade, cache em memória (com orçamento) e em disco. |
| `NetKit::CheckUrl` | Só `https://`/`wss://`; `http://`/`ws://` apenas para localhost, a não ser que o dono libere. |
| `NetKitJson` | Serializar, ler campos, `ToStruct`/`FromStruct` (JSON ↔ USTRUCT pelo nome das propriedades). |
| `FNetKitError` | Erro: `Status`, `Code`, `Message`, `DetailsJson`. |

Log: categoria `LogNetKit`.

## HTTP

```cpp
USTRUCT() struct FItem { GENERATED_BODY()
	UPROPERTY() FString Id;
	UPROPERTY() FString Name;
	UPROPERTY() float Price = 0.f;
};

TSharedRef<FNetKitHttpClient> Http = MakeShared<FNetKitHttpClient>(TEXT("https://api.example.com/v1"));
Http->SetAuth(MakeShared<FNetKitBearerAuth>(Token));
// Http->SetEnvelope(MakeShared<FNetKitDataErrorEnvelope>());   // se o servidor responde { data } / { error }

Http->SendStruct<FItem>(FNetKitHttpRequest::Make(TEXT("GET"), TEXT("/items/42")),
	[](const FItem& Item, const FNetKitError& Error)
	{
		if (Error.IsSet()) { /* Error.Status, Error.Code, Error.Message */ return; }
	});

// Corpo a partir de uma struct:
FNetKitHttpRequest Post = FNetKitHttpRequest::Make(TEXT("POST"), TEXT("/items"));
Post.Body = NetKitJson::Serialize(NetKitJson::FromStruct(NewItem).ToSharedRef());
Http->SendStruct<FItem>(Post, ...);
```

- `FNetKitHttpRequest::Make` marca GET/PUT/DELETE/HEAD/OPTIONS como idempotentes; POST/PATCH não repetem sozinhos.
- `bAuthenticated = false` manda o pedido sem assinatura (o próprio login, por exemplo).

### Token que renova (OAuth e afins)

```cpp
TSharedRef<FNetKitBearerAuth> Auth = MakeShared<FNetKitBearerAuth>(AccessToken);
Auth->SetRefresher([](TFunction<void(const FString&)> Done)
{
	// chame seu endpoint de refresh e depois Done(NovoToken), ou Done(TEXT("")) se falhou
});
Http->SetAuth(Auth);
```

Num 401, o cliente chama o refresh **uma vez só**, mesmo que dez pedidos falhem juntos, e repete cada pedido uma vez
com o token novo. Se o refresh falhar, o 401 original volta para quem pediu.

## WebSocket com protocolo

```cpp
TSharedRef<FNetKitSocketClient> Ws = MakeShared<FNetKitSocketClient>();
Ws->SetProtocol(MakeShared<FNetKitJsonRpcProtocol>());
Ws->OnEvent.AddLambda([](const FString& Name, const TSharedPtr<FJsonObject>& Msg) { /* notificação do servidor */ });
Ws->Connect(TEXT("wss://example.com/ws"));

const TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
Params->SetStringField(TEXT("room"), TEXT("lobby"));
Ws->Call(TEXT("join"), MakeShared<FJsonValueObject>(Params),
	[](const TSharedPtr<FJsonValue>& Result, const FNetKitError& Error) { /* ... */ });
```

Para outro servidor, implemente `INetKitSocketProtocol`:

| Método | Decide |
|---|---|
| `EncodeRequest(Método, Dados, Seq, OutKey)` | o texto da mensagem e a chave da resposta: um id feito de `Seq`, ou o próprio método se o servidor responde em ordem |
| `Classify(Msg)` | se a mensagem é resposta (a qual chave), resposta ao mais antigo, evento ou lixo |
| `ParseResponse(Msg, OutData)` | os dados ou o erro de uma resposta |
| `MakeHandshake` / `OnHandshakeResult` | o login logo após conectar e o que fazer com a resposta (pronto, parar, tentar de novo) |
| `GetHeartbeatMessage`, `RespondsInOrder`, `IsAuthLost` | ping, ordem das respostas, quando um erro significa "credencial perdida" |

Fila, limite de pendentes, timeout, reconexão e limite de tamanho continuam no cliente e servem para qualquer protocolo.
`ReconnectGuard` decide antes de cada reconexão (ex.: não reconectar com token vencido).

Sem protocolo (modo manual) ainda funciona: `OnMessage` + `CompleteRequest(Chave, Msg)` + `SendHandshake`/`MarkReady`.

## Texturas

```cpp
UNetKitTextureLoader* Loader = NewObject<UNetKitTextureLoader>(this);
FNetKitTextureLoaderConfig Cfg;
Cfg.MaxMemoryBytes = 1024ll * 1024 * 1024;
Loader->SetConfig(Cfg);
Loader->Load(Url, ENetKitTextureKind::Color, [](UTexture2D* Texture) { /* nullptr = falhou */ }, /*bHighPriority*/ true);
```

O cache em disco usa a URL como chave: deixe `bUseDiskCache` ligado só para URLs cujo conteúdo nunca muda.
