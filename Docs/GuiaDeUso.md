# NetKit — Guia de uso

Guia completo para usar o NetKit em **Blueprint** e em **C++** (Unreal Engine 5.8). Ele fala com qualquer servidor por
**HTTP (REST)** e **WebSocket** e também baixa **texturas** remotas.

> Resumo de uma linha: você descreve o servidor num **Perfil** (um Data Asset), pega uma **Conexão** a partir dele e
> usa os nós **NetKit HTTP Request** e **NetKit Socket Call**. O resto (URL base, token, novas tentativas, reconexão,
> fila, heartbeat) o plugin faz sozinho.

---

## Sumário

1. [Instalação](#1-instalação)
2. [Conceitos em 2 minutos](#2-conceitos-em-2-minutos)
3. [Blueprint: primeiro pedido HTTP](#3-blueprint-primeiro-pedido-http)
4. [Blueprint: o perfil campo a campo](#4-blueprint-o-perfil-campo-a-campo)
5. [Blueprint: autenticação](#5-blueprint-autenticação)
6. [Blueprint: trabalhando com JSON](#6-blueprint-trabalhando-com-json)
7. [Blueprint: WebSocket](#7-blueprint-websocket)
8. [Blueprint: protocolo de WebSocket próprio](#8-blueprint-protocolo-de-websocket-próprio)
9. [C++: HTTP](#9-c-http)
10. [C++: WebSocket](#10-c-websocket)
11. [Texturas remotas](#11-texturas-remotas)
12. [Erros: o que cada código significa](#12-erros-o-que-cada-código-significa)
13. [Segurança](#13-segurança)
14. [Receitas prontas](#14-receitas-prontas)
15. [Problemas comuns](#15-problemas-comuns)
16. [Limitações conhecidas](#16-limitações-conhecidas)

---

## 1. Instalação

1. A pasta `Plugins/NetKit` precisa estar no projeto. Em **Edit > Plugins**, confirme que **NetKit** está ativo.
2. **Só Blueprint:** não precisa fazer mais nada.
3. **C++:** adicione o módulo no `.Build.cs` do seu módulo:

   ```csharp
   PublicDependencyModuleNames.AddRange(new string[] { "NetKit", "Json" });
   ```

   Se outro **plugin** usa o NetKit, declare também a dependência no `.uplugin` dele:

   ```json
   "Plugins": [ { "Name": "NetKit", "Enabled": true } ]
   ```

O log do plugin fica na categoria **`LogNetKit`**. Para ver tudo, use `Log LogNetKit Verbose` no console.

---

## 2. Conceitos em 2 minutos

| Peça | O que é | Onde aparece |
|---|---|---|
| **Perfil** (`NetKitConnectionProfile`) | Data Asset com tudo sobre um servidor: endereços, autenticação, formato das respostas, protocolo do WebSocket e limites. | Content Browser |
| **Conexão** (`NetKitConnection`) | O objeto vivo que fala com o servidor. Guarda o token e tem o HTTP e o WebSocket prontos. | `Get NetKit Connection` |
| **JSON** (`NetKitJson`) | Um valor JSON qualquer (objeto, array, texto, número…) que você lê e monta com nós. | Saída dos pedidos, `Make JSON Object` |
| **Erro** (`NetKitError`) | `Status` (HTTP), `Code` (texto curto, como `timeout`), `Message` (para mostrar) e `DetailsJson`. | Pino `Error` dos nós |

No C++ as mesmas ideias são três peças trocáveis:

| Interface | Decide | Prontas |
|---|---|---|
| `INetKitAuth` | como cada pedido HTTP é assinado e como renovar o token num 401 | Bearer, Api Key, Basic |
| `INetKitEnvelope` | onde estão os dados e o erro na resposta HTTP | `Json` (REST puro), `DataError` (`{data}/{error}`) |
| `INetKitSocketProtocol` | o formato das mensagens do WebSocket | JSON-RPC 2.0, `{type, data}` padrão, Rocco |

---

## 3. Blueprint: primeiro pedido HTTP

Exemplo: buscar um item em `https://api.exemplo.com/v1/items/42`, que responde:

```json
{ "id": "42", "name": "Cadeira", "price": 199.9 }
```

**Passo 1, o perfil.** No Content Browser: botão direito > **Miscellaneous > Data Asset** > escolha
**NetKitConnectionProfile**. Dê o nome `DA_Loja` e, no Details, preencha:

- `Base Url` = `https://api.exemplo.com/v1`
- `Response Format` = `Json`

**Passo 2, a struct.** Crie uma struct de Blueprint `S_Item` com os campos `Id` (String), `Name` (String) e
`Price` (Float). Os nomes não precisam bater em maiúsculas e minúsculas (`price` no JSON preenche `Price`).

**Passo 3, o grafo.**

```
Event BeginPlay
 └─ Get NetKit Connection (Profile = DA_Loja) ──► Connection
     └─ NetKit HTTP Request
          Connection = Connection
          Verb       = GET
          Path       = "/items/42"
          ├─ On Success (Data, Status, Body)
          │    └─ JSON To Struct (Json = Data, Out Struct = variável S_Item) ──► Print Name
          └─ On Failure (Data, Status, Body, Error)
               └─ Print String (Error ► Message)
```

O que acontece por baixo:

- O caminho `/items/42` é somado ao `Base Url`.
- Os headers padrão e a autenticação do perfil são aplicados.
- Se a rede cair ou o servidor responder 429/502/503/504, o GET é repetido sozinho, com espera crescente.
- A resposta é lida conforme o `Response Format`. `Data` é a parte útil e `Body` é o texto cru.

### Os pinos do nó NetKit HTTP Request

| Pino | Para quê |
|---|---|
| `Connection` | A conexão (de `Get NetKit Connection` ou `Create NetKit Connection`). |
| `Verb` | GET, POST, PUT, PATCH, DELETE ou HEAD. |
| `Path` | Relativo ao `Base Url` (`/items/42`) ou absoluto (`https://outro.host/x`). |
| `Body` | Um `NetKitJson`, enviado como JSON. Deixe vazio no GET. |
| `Headers` *(avançado)* | Headers só deste pedido. Um nome igual a um header padrão substitui o padrão. |
| `Authenticated` *(avançado)* | Desligue no pedido de login, que ainda não tem token. |

Saídas: **On Success** sai para respostas 2xx que o formato conseguiu ler. **On Failure** sai para falha de rede,
URL recusada ou resposta de erro. Os dois entregam `Data`, `Status`, `Body` e `Error`.

> **Novas tentativas só para pedidos idempotentes:** GET, PUT, DELETE e HEAD são repetidos. POST e PATCH **nunca**
> são repetidos sozinhos, para não criar nada em dobro.

### Get NetKit Connection × Create NetKit Connection

- **`Get NetKit Connection (Profile)`**: devolve sempre **a mesma** conexão para o mesmo perfil, enquanto o jogo
  estiver aberto. Chame quantas vezes quiser, de qualquer Blueprint; o token definido numa tela vale nas outras.
- **`Create NetKit Connection (Profile)`**: cria uma conexão **só sua**. Guarde-a numa variável, senão ela é coletada
  pelo garbage collector. Use em **Editor Utility Widgets** (que não têm Game Instance) ou quando precisar de duas
  sessões separadas com o mesmo servidor.

Mudou o perfil com o jogo rodando? Chame **`Apply Profile`** na conexão. O token continua.

---

## 4. Blueprint: o perfil campo a campo

### HTTP

| Campo | Padrão | Explicação |
|---|---|---|
| `Base Url` | — | Ex.: `https://api.exemplo.com/v1`. Os `Path` dos pedidos são relativos a ele. |
| `Default Headers` | — | Vão em todo pedido. Ex.: `Accept` = `application/json`, `X-Client` = `MeuJogo`. |
| `Timeout Seconds` | 30 | Tempo máximo de cada tentativa. |
| `Max Retries` | 2 | Novas tentativas (0 a 5) para pedidos idempotentes, em falha de rede ou 429/502/503/504. O header `Retry-After` do servidor é respeitado (até 30 s). |
| `Response Format` | Json | Como ler a resposta (ver abaixo). |
| `Data Field` / `Error Field` | `data` / `error` | Só com `DataError`: o nome dos campos de dados e de erro. |

**Os dois formatos de resposta:**

- **`Json`, REST puro.** O corpo inteiro é o dado. Em erro (status fora de 2xx), a mensagem vem do primeiro campo que
  existir entre `message`, `detail`, `title` e `error`; se nenhum existir, ela fica "Erro HTTP 404.".

  ```json
  { "id": "42", "name": "Cadeira" }              ← sucesso: Data = o objeto todo
  { "message": "Item não encontrado" }           ← 404: Error.Message = "Item não encontrado"
  ```

- **`DataError`.** O servidor embrulha a resposta:

  ```json
  { "data": { "id": "42" } }                                         ← Data = { "id": "42" }
  { "error": { "code": "not_found", "message": "Não existe", "details": {...} } }
                                                                     ← Error.Code = "not_found"
  ```

### Autenticação

| Campo | Explicação |
|---|---|
| `Auth Type` | `None`, `Bearer` (header `Authorization: Bearer <token>`), `Api Key Header`, `Api Key Query` (vai na URL, `?X-Api-Key=...`) ou `Basic` (usuário e senha). |
| `Auth Name` | Nome do header ou do parâmetro da chave, como `X-Api-Key`. |
| `Api Key` | A chave. **Atenção:** o que for digitado aqui vai junto no jogo empacotado e pode ser extraído. Use só para chaves públicas ou limitadas, ou deixe vazio e chame `Set Api Key` em tempo de execução. |

### WebSocket

| Campo | Padrão | Explicação |
|---|---|---|
| `Web Socket Url` | — | Ex.: `wss://api.exemplo.com/ws`. |
| `Protocol` | None | `None` (você lê e manda mensagens à mão), `JsonRpc` (JSON-RPC 2.0) ou `Custom` (uma classe sua). |
| `Custom Protocol` | — | Com `Custom`: a classe filha de `NetKitSocketProtocol` (seção 8). |
| `Send Token On Connect` | off | Manda `Authorization: Bearer <token>` já na abertura, para servidores que autenticam a conexão em si. |
| `Heartbeat Message` | — | Texto enviado a cada intervalo, como `{"type":"ping"}`. Vazio usa o do protocolo, ou nenhum. |
| `Heartbeat Interval Seconds` | 5 | Intervalo do heartbeat. |
| `Auto Reconnect` | on | Reconecta quando a conexão cai. |
| `Reconnect Delay Seconds` / `Max Reconnect Delay Seconds` | 1 / 30 | Espera da 1ª reconexão e o teto. A espera dobra a cada falha, com variação aleatória de ±20%. |
| `Request Timeout Seconds` | 25 | Tempo máximo esperando a resposta de um `Socket Call`. |
| `Max Pending Requests` | 32 | Quantos pedidos podem estar no servidor esperando resposta ao mesmo tempo. Os demais esperam na fila local, em ordem. |
| `Max Queued Requests` | 256 | Tamanho da fila local. Passou disso, o pedido falha na hora com `too_many_requests`. |
| `Max Message KB` | 0 | Limite de tamanho das mensagens enviadas (0 = sem limite). |
| `Log Traffic` | off | Loga cada mensagem em `LogNetKit`. O handshake (que tem credenciais) nunca é logado. |

### Segurança

| Campo | Explicação |
|---|---|
| `Allow Insecure Connections` | Libera `http://` e `ws://` para qualquer host. **Só para testes**: token e senha viajariam sem criptografia. Sem ele, só `https://` e `wss://` são aceitos (e `http`/`ws` para `localhost`/`127.0.0.1`). |

---

## 5. Blueprint: autenticação

Credenciais **nunca** ficam no perfil: você as passa para a conexão em tempo de execução, e elas duram até o jogo
fechar.

| Nó | Quando |
|---|---|
| `Set Token (Token)` | `Auth Type = Bearer`. Também chega ao handshake de um protocolo próprio e ao `Send Token On Connect`. |
| `Has Token` | Para saber se já fez login. |
| `Set Basic Credentials (User, Password)` | `Auth Type = Basic`. Só o header pronto é guardado, não a senha. |
| `Set Api Key (Key)` | `Auth Type = Api Key ...`. Substitui a chave do perfil. |

### Fluxo típico de login com token

```
Botão "Entrar" clicado
 └─ Make JSON Object ─► Set String Field ("email", Email) ─► Set String Field ("password", Senha) ──► Corpo
     └─ NetKit HTTP Request (POST, "/auth/login", Body = Corpo, Authenticated = false)
          ├─ On Success (Data)
          │    └─ Get String Field (Data, "token") ─► Set Token (Connection, token)
          │         └─ abre a próxima tela; dali em diante todo pedido vai assinado
          └─ On Failure (Error) ─► mostra Error.Message
```

> **Token que vence:** em Blueprint, trate o `Status = 401` no `On Failure` (faça login de novo e repita). Em C++
> existe o refresh automático (seção 9.3).

---

## 6. Blueprint: trabalhando com JSON

Todos os nós ficam na categoria **NetKit | JSON**.

### Ler

| Nó | Faz |
|---|---|
| `Parse JSON (Text)` | Texto → `NetKitJson`. `Ok` diz se o texto era JSON válido. |
| `Get Type` | `Null`, `String`, `Number`, `Boolean`, `Array` ou `Object`. |
| `Has Field (Name)` | O objeto tem esse campo? |
| `Get String Field`, `Get Number Field`, `Get Integer Field`, `Get Bool Field` | Lê um campo. Se ele não existir ou for de outro tipo, devolve o `Default`. |
| `Get Field (Name)` | Um campo como `NetKitJson` (para objetos dentro de objetos). |
| `Get Field Names` | Os nomes dos campos. |
| `Get Items` | Os itens de um array, para usar com `For Each`. |
| `Num` | Itens do array, ou campos do objeto. |
| `As String`, `As Number`, `As Integer`, `As Bool`, `Is Null` | O próprio valor, quando ele não é um objeto. |
| `To JSON String (Pretty)` | Volta para texto (bom para `Print String` ao depurar). |

### Montar

| Nó | Faz |
|---|---|
| `Make JSON Object`, `Make JSON Array` | Começa um objeto ou um array vazio. |
| `Make JSON String/Number/Bool/Null` | Um valor solto. |
| `Set String Field`, `Set Number Field`, `Set Bool Field`, `Set Null Field`, `Set Field` | Escreve um campo e devolve o próprio objeto, para encadear. |
| `Remove Field` | Remove um campo. |
| `Add Item` | Adiciona ao fim de um array. |

Exemplo, montando `{"name":"Mesa","tags":["sala","madeira"],"stock":{"qty":3}}`:

```
Make JSON Array ─► Add Item (Make JSON String "sala") ─► Add Item (Make JSON String "madeira") ──► Tags
Make JSON Object ─► Set Number Field ("qty", 3) ──► Stock
Make JSON Object ─► Set String Field ("name", "Mesa") ─► Set Field ("tags", Tags) ─► Set Field ("stock", Stock)
```

### JSON ↔ struct (o caminho mais prático)

- **`JSON To Struct (Json, Out Struct)`**: ligue uma **variável** de struct no `Out Struct` (o pino aceita qualquer
  struct, de C++ ou de Blueprint). Os campos são casados pelo nome, sem diferenciar maiúsculas. Campo ausente fica com
  o valor padrão; arrays, structs dentro de structs e enums (pelo nome do valor) funcionam. Devolve `false` se o JSON
  não for um objeto.
- **Para uma lista** (`[ {...}, {...} ]`): `Get Items` → `For Each` → `JSON To Struct` em cada item → `Add` num array.
  Ou embrulhe a lista numa struct com um campo array.
- **`Struct To JSON (Struct)`**: o inverso, para montar o corpo de um POST. Os nomes saem com a inicial minúscula
  (`ProductId` → `productId`).

```
Make S_NovoPedido (ProductId = "42", Qty = 2) ─► Struct To JSON ─► NetKit HTTP Request (POST, "/orders", Body)
```

---

## 7. Blueprint: WebSocket

### 7.1 Ligar e acompanhar

```
Event BeginPlay
 └─ Get NetKit Connection (DA_Chat) ─► Connection (guarde numa variável)
     ├─ Bind Event to On Socket State Changed ─► (State) atualiza o ícone "online"
     ├─ Bind Event to On Socket Event          ─► (Name, Message) trata o que o servidor mandar
     └─ Connect Socket ─► Return Value false? ─► Print (Error ► Message)
```

`Connect Socket` usa o `Web Socket Url` do perfil. O pino avançado `Url` troca o endereço só nessa chamada. Ele
devolve `false` na hora se o endereço estiver vazio ou for recusado pela regra de segurança.

**Estados (`Get Socket State`, `On Socket State Changed`):**

| Estado | Significa |
|---|---|
| `Disconnected` | Fechado (antes de conectar, depois de `Disconnect Socket`, ou parado por erro). |
| `Connecting` | Abrindo a conexão. |
| `Handshaking` | Aberto, esperando a resposta do login (só com protocolo que tem handshake). |
| `Ready` | Pronto. Os pedidos da fila começam a sair. |
| `Reconnecting` | Caiu; vai tentar de novo após a espera. |

### 7.2 Pedir e esperar a resposta: NetKit Socket Call

Precisa de um `Protocol` no perfil (`JsonRpc` ou `Custom`).

```
NetKit Socket Call (Connection, Method = "join", Data = {"room":"lobby"})
 ├─ On Success (Data)  ─► ...
 └─ On Failure (Error) ─► Error.Code = "timeout" / "not_connected" / erro do servidor
```

- Pode chamar **antes** de o socket ficar `Ready`: o pedido espera na fila e sai quando a conexão ficar pronta.
- Se a conexão cair, os pedidos já enviados falham com `connection_lost`. Os que ainda estavam na fila esperam a
  reconexão.

### 7.3 Eventos

| Evento | Quando |
|---|---|
| `On Socket Event (Name, Message)` | O servidor mandou algo por conta própria (uma notificação). `Name` vem do protocolo. Precisa de protocolo. |
| `On Socket Message (Message)` | **Toda** mensagem JSON recebida, respostas incluídas. Bom para log e para o modo sem protocolo. |
| `On Socket State Changed (State)` | Mudou de estado. |
| `On Socket Closed (Code, Reason, Will Reconnect)` | A conexão fechou. `Will Reconnect` diz se vai tentar de novo. |
| `On Handshake Succeeded (Data)` | O login do socket foi aceito (`Data` = a resposta). |
| `On Handshake Failed (Error)` | O login do socket foi recusado. |
| `On Auth Lost (Error)` | O servidor disse que a credencial não vale mais (401). Não reconecta até um novo `Connect Socket`. |

### 7.4 Sem protocolo (modo manual)

Com `Protocol = None`, use **`Send Socket Message (Message)`** para enviar e **`On Socket Message`** para receber.
Não há casamento de respostas nem `Socket Call`; você mesmo decide o que cada mensagem é. Nesse modo o socket fica
`Ready` assim que abre.

### 7.5 JSON-RPC 2.0 pronto

Com `Protocol = JsonRpc`:

```json
→ { "jsonrpc": "2.0", "id": 7, "method": "join", "params": { "room": "lobby" } }
← { "jsonrpc": "2.0", "id": 7, "result": { "users": 3 } }              ← On Success, Data = { "users": 3 }
← { "jsonrpc": "2.0", "id": 8, "error": { "code": -32601, "message": "Method not found" } }
                                                                         ← On Failure, Error.Status = -32601
← { "jsonrpc": "2.0", "method": "userJoined", "params": {...} }        ← On Socket Event, Name = "userJoined"
```

As respostas são casadas pelo `id`, então podem chegar fora de ordem. Não há handshake.

---

## 8. Blueprint: protocolo de WebSocket próprio

Para um servidor com formato próprio: crie uma **Blueprint Class** filha de **`NetKitSocketProtocol`**, escolha
`Protocol = Custom` no perfil e selecione a classe em `Custom Protocol`.

### 8.1 O formato padrão (talvez você nem precise sobrescrever nada)

Sem sobrescrever nada, a classe já entende este formato:

```json
→ { "type": "join", "data": { "room": "lobby" } }
← { "type": "join", "status": 200, "data": { "users": 3 } }        ← resposta (tem "status"), casada pelo "type"
← { "type": "join", "status": 403, "error": { "code": "forbidden", "message": "Sala fechada" } }
← { "type": "chat", "data": { "text": "oi" } }                     ← evento (sem "status"), Name = "chat"
```

Como as respostas são casadas pelo `type`, o padrão supõe que o servidor responde **na ordem** em que recebeu.

### 8.2 O que dá para sobrescrever

No painel **My Blueprint > Functions > Override**:

| Função | Entra | Sai | Decide |
|---|---|---|---|
| `Encode Request` | Method, Data, Sequence | texto, `Out Key` | O texto a enviar e a **chave** pela qual a resposta será casada. Use `Sequence` (número único por pedido) como id, ou o próprio `Method` se o servidor responde em ordem. |
| `Classify` | Message | tipo, `Out Key` | Se a mensagem é `Response` (com a chave dela), `Response To Oldest` (responde ao pedido mais antigo, como um erro genérico), `Event` (chave = nome do evento) ou `Ignore` (um pong, por exemplo). |
| `Parse Response` | Message | `true` + `Out Data`, ou `false` + `Out Error` | Os dados de uma resposta de sucesso, ou o erro. |
| `Make Handshake` | — | `true` + Method + Data | Um login enviado logo após conectar. A variável **`Token`** tem o que foi passado em `Set Token`. |
| `Get Heartbeat Message` | — | texto | O ping periódico. |
| `Responds In Order` | — | bool | O servidor responde na ordem? (padrão: sim) |

### 8.3 Exemplo: servidor com id e login no socket

O servidor fala assim:

```json
→ { "op": "auth", "id": "1", "args": { "token": "abc" } }
← { "re": "1", "ok": true, "result": { "user": "ana" } }
→ { "op": "move", "id": "2", "args": { "x": 10 } }
← { "re": "2", "ok": false, "err": "posição inválida" }
← { "push": "playerMoved", "body": { ... } }
```

1. **Encode Request:** monte `Make JSON Object` → `Set String Field("op", Method)` → `Set String Field("id",
   ToString(Sequence))` → `Set Field("args", Data)`. Devolva `To JSON String` e ligue `Out Key = ToString(Sequence)`.
2. **Classify:** se `Has Field("re")`, devolva `Response` com `Out Key = Get String Field("re")`. Se
   `Has Field("push")`, devolva `Event` com `Out Key = Get String Field("push")`. Senão, `Ignore`.
3. **Parse Response:** se `Get Bool Field("ok")`, devolva `true` com `Out Data = Get Field("result")`. Senão, devolva
   `false` com `Out Error` = `Make NetKitError (Status 400, Code "server_error", Message = Get String Field("err"))`.
   Um erro precisa de `Status` diferente de 0 **ou** de um `Code`, senão ele conta como "sem erro".
4. **Make Handshake:** devolva `true`, `Out Method = "auth"` e `Out Data = Make JSON Object → Set String Field("token",
   Token)`.
5. **Responds In Order:** devolva `false` (casamos pelo id).

Agora `Set Token` → `Connect Socket` faz o login sozinho, e `NetKit Socket Call ("move", {"x":10})` cai no
`On Success` ou no `On Failure` certo.

**O que acontece com o resultado do handshake:**

| Resposta | O cliente faz |
|---|---|
| Sucesso | Fica `Ready`, manda a fila e dispara `On Handshake Succeeded`. |
| Erro 400, 401 ou 403 | Para de vez (credencial errada não melhora tentando de novo) e dispara `On Handshake Failed`. |
| Sem resposta a tempo | Reconecta. |
| Conexão caiu no meio | Espera a reconexão normal. |
| Outro erro (500, 429…) | Reconecta com espera. |

---

## 9. C++: HTTP

Tudo é C++ puro (sem UObject) e os callbacks rodam no **game thread**.

### 9.1 Básico

```cpp
#include "NetKitHttpClient.h"
#include "NetKitAuth.h"
#include "NetKitEnvelope.h"

USTRUCT() struct FItem
{
	GENERATED_BODY()
	UPROPERTY() FString Id;
	UPROPERTY() FString Name;
	UPROPERTY() float Price = 0.f;
};

// Guarde o TSharedRef num membro: o pedido em curso mantém o cliente vivo, mas a configuração vive nele.
Http = MakeShared<FNetKitHttpClient>(TEXT("https://api.exemplo.com/v1"));
Http->SetDefaultHeader(TEXT("Accept"), TEXT("application/json"));
Http->SetTimeout(20.f);
Http->SetMaxRetries(3);
Http->SetAuth(MakeShared<FNetKitBearerAuth>(Token));
Http->SetEnvelope(MakeShared<FNetKitDataErrorEnvelope>());   // só se o servidor responde { data } / { error }

// Direto para struct (ou TArray<FItem> para uma lista):
Http->SendStruct<FItem>(FNetKitHttpRequest::Make(TEXT("GET"), TEXT("/items/42")),
	[](const FItem& Item, const FNetKitError& Error)
	{
		if (Error.IsSet())
		{
			UE_LOG(LogTemp, Warning, TEXT("%s"), *Error.ToString());
			return;
		}
		// Item.Name ...
	});
```

**Três formas de enviar:**

| Método | Entrega |
|---|---|
| `Send(Request, OnDone)` | A resposta crua (`Status`, `Headers`, `Body`, `Attempts`). Não passa pelo envelope. |
| `SendJson(Request, OnDone)` | O `Data` já extraído pelo envelope, ou o erro. |
| `SendStruct<T>(Request, OnDone)` | `SendJson` mais a conversão para `T` ou `TArray<T>`. Formato errado vira `parse_error`. |

**O pedido (`FNetKitHttpRequest`):**

```cpp
FNetKitHttpRequest Post = FNetKitHttpRequest::Make(TEXT("POST"), TEXT("/items"));   // bIdempotent pelo verbo
Post.Body = NetKitJson::Serialize(NetKitJson::FromStruct(NewItem).ToSharedRef());
Post.Headers.Add(TEXT("Idempotency-Key"), FGuid::NewGuid().ToString());
Post.bIdempotent = true;          // só se o servidor garante que repetir é seguro
Post.TimeoutSeconds = 60.f;       // <= 0 usa o do cliente
// Post.bAuthenticated = false;   // para o próprio login
// Post.ContentType = TEXT("text/plain");
```

Para pôr valores na URL, use `FNetKitHttpClient::UrlEncode(Valor)`:

```cpp
TEXT("/search?q=") + FNetKitHttpClient::UrlEncode(Texto)
```

### 9.2 Autenticações prontas

```cpp
Http->SetAuth(MakeShared<FNetKitBearerAuth>(Token));                           // Authorization: Bearer ...
Http->SetAuth(MakeShared<FNetKitApiKeyAuth>(TEXT("X-Api-Key"), Key, false));   // header
Http->SetAuth(MakeShared<FNetKitApiKeyAuth>(TEXT("api_key"), Key, true));      // ?api_key=...
Http->SetAuth(MakeShared<FNetKitBasicAuth>(User, Password));                   // Authorization: Basic ...
Http->SetAuth(nullptr);                                                        // sem assinatura
```

Para outro esquema (HMAC, assinatura por pedido…), herde de `INetKitAuth` e implemente `Apply(FNetKitHttpRequest&)`.
Ele roda **a cada tentativa**, então timestamps e assinaturas ficam sempre novos.

### 9.3 Token que renova sozinho

```cpp
TSharedRef<FNetKitBearerAuth> Auth = MakeShared<FNetKitBearerAuth>(AccessToken);
Auth->SetRefresher([WeakThis = TWeakObjectPtr<UMeuObjeto>(this)](TFunction<void(const FString&)> Done)
{
	UMeuObjeto* This = WeakThis.Get();
	if (!This) { Done(TEXT("")); return; }

	FNetKitHttpRequest Req = FNetKitHttpRequest::Make(TEXT("POST"), TEXT("/auth/refresh"));
	Req.bAuthenticated = false;
	Req.Body = FString::Printf(TEXT("{\"refreshToken\":\"%s\"}"), *This->RefreshToken);
	This->Http->SendJson(Req, [Done](const TSharedPtr<FJsonValue>& Data, const FNetKitError& Error)
	{
		const TSharedPtr<FJsonObject>* Obj = nullptr;
		const bool bOk = !Error.IsSet() && Data.IsValid() && Data->TryGetObject(Obj);
		Done(bOk ? NetKitJson::GetString(*Obj, TEXT("accessToken")) : FString());
	});
});
Http->SetAuth(Auth);
```

Num 401, o cliente chama o refresh **uma vez só**, mesmo que vários pedidos falhem juntos, e repete cada um **uma vez**
com o token novo. `Done(TEXT(""))` significa que o refresh falhou, e então o 401 original volta para quem pediu.

### 9.4 Envelope próprio

```cpp
// Servidor responde { "ok": true, "payload": ... } ou { "ok": false, "reason": "..." }
class FMeuEnvelope : public INetKitEnvelope
{
public:
	virtual FNetKitError Parse(const FNetKitHttpResponse& Response, TSharedPtr<FJsonValue>& OutData) const override
	{
		const TSharedPtr<FJsonObject> Obj = NetKitJson::Deserialize(Response.Body);   // null se não for um objeto JSON
		if (!Obj.IsValid())
		{
			return FNetKitError::Make(Response.Status, TEXT("parse_error"), TEXT("Resposta inválida."));
		}
		if (Obj->GetBoolField(TEXT("ok")))
		{
			OutData = Obj->TryGetField(TEXT("payload"));
			return FNetKitError();
		}
		return FNetKitError::Make(Response.Status, TEXT("server_error"), Obj->GetStringField(TEXT("reason")));
	}
};
Http->SetEnvelope(MakeShared<FMeuEnvelope>());
```

Helpers de `NetKitJson.h`:

| Função | Faz |
|---|---|
| `Serialize(Objeto)` / `SerializeValue(Valor)` | JSON → texto compacto. |
| `Deserialize(Texto)` | Texto → `FJsonObject` (null se não for um objeto). |
| `GetString(Objeto, Campo)` / `GetObject(Objeto, Campo)` | Lê um campo sem dar erro quando ele falta. |
| `GetIdString(Objeto, Campo)` | Lê um id que pode vir como texto ou número. |
| `ToStruct(Valor, Struct)` / `ToStruct(Valor, TArray)` / `FromStruct(Struct)` | JSON ↔ USTRUCT pelo nome das propriedades. |

### 9.5 Usando a conexão de Blueprint em C++

```cpp
UNetKitConnection* Conn = UNetKitSubsystem::GetNetKitConnection(this, Profile);
TSharedPtr<FNetKitHttpClient> Http = Conn->GetHttp();
TSharedPtr<FNetKitSocketClient> Socket = Conn->GetSocket();
```

Assim C++ e Blueprint dividem o mesmo token, os mesmos headers e o mesmo socket.

---

## 10. C++: WebSocket

### 10.1 Com protocolo (recomendado)

```cpp
#include "NetKitSocketClient.h"

Ws = MakeShared<FNetKitSocketClient>();

FNetKitSocketClient::FConfig Config;
Config.HeartbeatIntervalSeconds = 10.f;
Config.RequestTimeoutSeconds = 15.f;
Config.MaxMessageBytes = 1024 * 1024;
Ws->SetConfig(Config);
Ws->SetProtocol(MakeShared<FNetKitJsonRpcProtocol>());

Ws->OnStateChanged.AddLambda([](ENetKitSocketState State) { /* ... */ });
Ws->OnEvent.AddLambda([](const FString& Name, const TSharedPtr<FJsonObject>& Msg) { /* notificação */ });
Ws->OnAuthLost.AddLambda([](const FNetKitError& Error) { /* login de novo */ });

const FNetKitError Err = Ws->Connect(TEXT("wss://exemplo.com/ws"));
if (Err.IsSet()) { /* URL vazia ou recusada */ }

const TSharedRef<FJsonObject> Params = MakeShared<FJsonObject>();
Params->SetStringField(TEXT("room"), TEXT("lobby"));
Ws->Call(TEXT("join"), MakeShared<FJsonValueObject>(Params),
	[](const TSharedPtr<FJsonValue>& Result, const FNetKitError& Error) { /* ... */ });
```

> **Cuidado com ciclos:** dentro de lambdas guardadas no próprio cliente (`OnEvent`, `ReconnectGuard`…), capture o
> cliente como `TWeakPtr` e nunca como `TSharedRef`, senão ele nunca é liberado.

**Principais itens de `FConfig`** (além dos que existem no perfil):

| Campo | Explicação |
|---|---|
| `ReceiveMemoryLimitBytes` | Limite das mensagens recebidas no socket da engine (padrão 8 MB). |
| `bRequireHandshake` | Modo manual: `false` deixa o socket `Ready` assim que abre. |
| `bResponsesInOrder` | Modo manual: avisa no log quando uma resposta casa com um pedido mais novo que o mais antigo. |
| `SubProtocol` | `Sec-WebSocket-Protocol`. |
| `UpgradeHeaders` | Headers extras na abertura (ex.: `Authorization`). |

**Controles úteis:**

| Método | Faz |
|---|---|
| `Disconnect()` | Fecha sem reconectar. Pedidos pendentes e da fila falham com `not_connected`. |
| `Reconnect()` | Fecha e tenta de novo depois, com um socket novo. |
| `Stop(Error)` | Fecha de vez com esse erro; só volta com um novo `Connect`. |
| `BlockReconnect()` | Mantém a conexão atual, mas não reconecta se cair. |
| `ReconnectGuard` | Função chamada antes de cada reconexão; devolver `false` cancela a reconexão. |
| `SendRaw(Text)` | Manda sem esperar resposta (fora da fila). |
| `GetPendingCount()` / `GetQueuedCount()` | Quantos pedidos estão no servidor e quantos na fila local. |

### 10.2 Escrevendo um protocolo em C++

Herde de `INetKitSocketProtocol`. O exemplo segue o servidor da seção 8.3:

```cpp
class FMeuProtocolo : public INetKitSocketProtocol
{
public:
	FString Token;

	virtual FString EncodeRequest(const FString& Method, const TSharedPtr<FJsonValue>& Data, int64 Sequence, FString& OutKey) const override
	{
		OutKey = LexToString(Sequence);
		const TSharedRef<FJsonObject> Root = MakeShared<FJsonObject>();
		Root->SetStringField(TEXT("op"), Method);
		Root->SetStringField(TEXT("id"), OutKey);
		if (Data.IsValid()) Root->SetField(TEXT("args"), Data);
		return NetKitJson::Serialize(Root);
	}

	virtual FNetKitIncoming Classify(const TSharedPtr<FJsonObject>& Msg) const override
	{
		FString Key;
		if (Msg->TryGetStringField(TEXT("re"), Key))   return FNetKitIncoming::Response(Key);
		if (Msg->TryGetStringField(TEXT("push"), Key)) return FNetKitIncoming::Event(Key);
		return FNetKitIncoming::Ignore();
	}

	virtual FNetKitError ParseResponse(const TSharedPtr<FJsonObject>& Msg, TSharedPtr<FJsonValue>& OutData) const override
	{
		if (Msg->GetBoolField(TEXT("ok")))
		{
			OutData = Msg->TryGetField(TEXT("result"));
			if (!OutData.IsValid()) OutData = MakeShared<FJsonValueNull>();
			return FNetKitError();
		}
		return FNetKitError::Make(400, TEXT("server_error"), Msg->GetStringField(TEXT("err")));
	}

	virtual bool MakeHandshake(FString& OutMethod, TSharedPtr<FJsonValue>& OutData) const override
	{
		const TSharedRef<FJsonObject> Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("token"), Token);
		OutMethod = TEXT("auth");
		OutData = MakeShared<FJsonValueObject>(Args);
		return true;
	}

	virtual FString GetHeartbeatMessage() const override { return TEXT("{\"op\":\"ping\"}"); }
	// RespondsInOrder: false (padrão) porque casamos pelo id.
	// OnHandshakeResult / IsAuthLost: sobrescreva só se as regras padrão (seção 8.3) não servirem.
};
```

O plugin `RoccoViewerAPI` tem um exemplo real em `Source/.../Private/RoccoSocketProtocol.cpp`.

### 10.3 Modo manual

Sem `SetProtocol`, você cuida de tudo:

```cpp
Ws->OnOpened.AddLambda([Weak = TWeakPtr<FNetKitSocketClient>(Ws)]()
{
	if (TSharedPtr<FNetKitSocketClient> S = Weak.Pin())
	{
		S->SendHandshake(TEXT("auth"), TEXT("{\"type\":\"auth\",\"token\":\"...\"}"),
			[Weak](const TSharedPtr<FJsonObject>& Msg, const FNetKitError& Error)
			{
				if (TSharedPtr<FNetKitSocketClient> S2 = Weak.Pin())
				{
					if (Error.IsSet()) S2->Stop(Error); else S2->MarkReady();
				}
			});
	}
});
Ws->OnMessage.AddLambda([Weak = TWeakPtr<FNetKitSocketClient>(Ws)](const TSharedPtr<FJsonObject>& Msg, const FString&)
{
	TSharedPtr<FNetKitSocketClient> S = Weak.Pin();
	const FString Type = Msg->GetStringField(TEXT("type"));
	if (S && !S->CompleteRequest(Type, Msg))
	{
		// não era resposta de nada: é um evento
	}
});

Ws->SendRequest(TEXT("list"), TEXT("{\"type\":\"list\"}"),
	[](const TSharedPtr<FJsonObject>& Msg, const FNetKitError& Error) { /* ... */ });
```

---

## 11. Texturas remotas

`UNetKitTextureLoader` baixa imagens (PNG, JPG, TGA, BMP, EXR…) e entrega um `UTexture2D`. Ele **não aplica** a
textura em material nenhum; isso fica com você.

```cpp
#include "NetKitTextureLoader.h"

UPROPERTY() TObjectPtr<UNetKitTextureLoader> Loader;   // membro, para não ser coletado

Loader = NewObject<UNetKitTextureLoader>(this);
FNetKitTextureLoaderConfig Cfg;
Cfg.MaxMemoryBytes = 1024ll * 1024 * 1024;   // orçamento do cache em memória (1 GB)
Cfg.MaxResolution  = 2048;                   // reduz o que passar disso
Cfg.Headers.Add(TEXT("Authorization"), TEXT("Bearer ") + CdnToken);   // CDN privado
Loader->SetConfig(Cfg);

Loader->Load(Url, ENetKitTextureKind::Color,
	[WeakMid = TWeakObjectPtr<UMaterialInstanceDynamic>(Mid)](UTexture2D* Texture)
	{
		if (Texture && WeakMid.IsValid())
		{
			WeakMid->SetTextureParameterValue(TEXT("BaseColor"), Texture);
		}
	},
	/*bHighPriority*/ true);
```

**Tipos (`ENetKitTextureKind`):**

| Tipo | Para |
|---|---|
| `Color` | Cor em sRGB: base color, albedo, imagens de UI. |
| `Normal` | Normal map (linear, compressão Normalmap). |
| `Linear` | Dados lineares: ORM, roughness, AO, máscaras. |

**Configuração (`FNetKitTextureLoaderConfig`):**

| Campo | Padrão | Explicação |
|---|---|---|
| `DiskCacheDir` | `Saved/NetKitTextureCache` | Pasta do cache em disco. |
| `bUseDiskCache` | on | Guarda os arquivos baixados, usando a URL como chave. **Deixe ligado só se o conteúdo de uma URL nunca muda.** |
| `bGenerateMips` | on | Gera mipmaps (fora do game thread). |
| `MaxResolution` | 0 | Reduz imagens acima disso no lado maior (0 = sem limite). |
| `MaxConcurrentDownloads` | 3 | Downloads em paralelo. |
| `MaxDownloadBytes` | 256 MB | Cancela downloads maiores. |
| `MaxDimension` | 8192 | Recusa imagens maiores, lendo só o cabeçalho, antes de decodificar. |
| `MaxMemoryBytes` | 2 GB | Orçamento do cache em memória; sai primeiro a menos usada (0 = sem limite). |
| `DownloadTimeoutSeconds` | 300 | Tempo máximo do download. |

**Outras funções:** `FindCached`, `IsLoading`, `Unload`, `ClearMemoryCache`, `GetCachedBytes`, `ClearDiskCache` e
`PruneDiskCacheAsync(MaxBytes)` (apaga os arquivos menos usados até a pasta caber no limite).

Pedir a mesma URL duas vezes enquanto ela ainda baixa **não** baixa duas vezes: os dois callbacks recebem a mesma
textura.

---

## 12. Erros: o que cada código significa

Todo erro é um `FNetKitError`. Mostre `Message` ao usuário e decida a lógica por `Code` e `Status`.

| `Code` | `Status` | Quando |
|---|---|---|
| `not_configured` | 0 | Pedido com caminho relativo, mas sem `Base Url`. |
| `insecure_url` | 0 | URL recusada pela regra de segurança (`http://` fora do localhost, endereço inválido). |
| `network_error` | 0 | Não houve resposta: sem internet, DNS, timeout HTTP, conexão recusada. |
| `http_error` | 4xx/5xx | Resposta de erro sem um código do servidor (formato `Json`). |
| *(código do servidor)* | 4xx/5xx | No formato `DataError`, o `code` que o servidor mandou (ex.: `not_found`). |
| `unknown_error` | qualquer | O servidor mandou erro sem código. |
| `parse_error` | qualquer | A resposta não é JSON válido, ou não tem o formato da struct. |
| `no_connection` | 0 | Nó chamado sem conexão (pino `Connection` vazio). |
| `not_connected` | 0 | WebSocket fechado com `Disconnect` enquanto o pedido esperava. |
| `connection_lost` | 0 | A conexão caiu com o pedido já enviado. |
| `connection_reset` | 0 | Um novo `Connect` substituiu a conexão anterior. |
| `reconnect_cancelled` | 0 | O `ReconnectGuard` cancelou a reconexão. |
| `timeout` | 0 | O WebSocket não respondeu dentro de `Request Timeout Seconds`. |
| `too_many_requests` | 429 | A fila local do WebSocket está cheia (`Max Queued Requests`). |
| `payload_too_large` | 400 | A mensagem passou de `Max Message KB`. |
| `no_protocol` | 0 | A classe de protocolo Blueprint deixou de existir. |
| `jsonrpc_error` | código JSON-RPC | Erro de JSON-RPC (`Status` negativo para erros do protocolo, como -32601). |

**Regra prática:** `Status = 0` significa que não houve resposta do servidor. Status 401 significa login de novo.
Os outros 4xx são erro do pedido, e 5xx é problema do servidor.

---

## 13. Segurança

- **Só conexões criptografadas.** `https://` e `wss://` são aceitos sempre. `http://` e `ws://` só para
  `localhost`/`127.0.0.1`/`::1`, a não ser que `Allow Insecure Connections` esteja ligado (nunca ligue isso num build
  publicado).
- **Segredos fora dos assets.** Token e senha só por `Set Token` e `Set Basic Credentials`. Uma `Api Key` digitada no
  perfil vai junto no `.pak` e pode ser extraída.
- **Logs.** Os logs HTTP mostram o caminho sem a assinatura (sem `?api_key=`). O handshake do WebSocket nunca aparece
  no log de tráfego. Mesmo assim, deixe `Log Traffic` desligado em builds publicados.
- **Limites.** Tamanho de mensagem, fila e pedidos simultâneos têm limites para que um servidor com problema não
  derrube o jogo. O carregador de texturas recusa downloads e imagens gigantes antes de decodificar.
- **Domínios.** Hoje não há uma lista de domínios permitidos: um `Path` absoluto, ou uma URL de textura vinda do
  servidor, pode apontar para qualquer host com `https`. Se as URLs vêm de fora, valide o host antes de pedir.

---

## 14. Receitas prontas

### 14.1 Lista paginada (REST)

```
NetKit HTTP Request (GET, "/items?page=" + Page + "&size=20")
 └─ On Success (Data)
     └─ Get Items (Get Field (Data, "items")) ─► For Each ─► JSON To Struct (S_Item) ─► Add ao array
     └─ Get Bool Field (Data, "hasMore") ─► guarda para o botão "carregar mais"
```

### 14.2 Atualizar parcialmente (PATCH)

```
Make JSON Object ─► Set Number Field ("price", 149.9)
 └─ NetKit HTTP Request (PATCH, "/items/42", Body)
```

Lembre: PATCH não é repetido sozinho em caso de falha.

### 14.3 Chat em tempo real

1. No perfil: `Web Socket Url`, `Protocol = Custom` com o padrão `{type, data}` e `Heartbeat Message =
   {"type":"ping"}`.
2. `Bind Event to On Socket Event`: com `Name == "message"`, use `Get Field(Message, "data")` → `JSON To Struct
   (S_ChatMsg)` → adiciona na tela.
3. Enviar: `NetKit Socket Call ("send", {"text": ...})`. O `On Success` confirma que o servidor recebeu.
4. `On Socket State Changed`: mostra "reconectando…" quando o estado for `Reconnecting`.

### 14.4 Duas APIs no mesmo jogo

Um perfil por servidor (`DA_Loja`, `DA_Ranking`). Cada `Get NetKit Connection` devolve a conexão de cada um, com seu
token e suas regras. Nada é compartilhado entre elas.

---

## 15. Problemas comuns

| Sintoma | Causa provável |
|---|---|
| `insecure_url` com um servidor local de testes em outra máquina (`http://192.168...`) | Só `localhost` é liberado. Ligue `Allow Insecure Connections` **apenas** no perfil de testes. |
| `not_configured` | `Base Url` vazio, ou o perfil foi editado e falta chamar `Apply Profile`. |
| `JSON To Struct` devolve `false` | O `Data` não é um objeto (é um array? use `Get Items`) ou o pino `Out Struct` não está ligado a uma variável. |
| Struct volta com campos vazios | Nome do campo diferente do JSON (`product_id` × `ProductId` não casam). Renomeie o campo da struct para o nome do JSON. |
| `Socket Call` sempre dá `timeout` | O protocolo não reconhece a resposta: confira o `Classify` e a `Out Key` do `Encode Request` (as duas chaves têm de ser iguais). Ligue `Log Traffic` para ver o que chega. |
| `On Socket Event` nunca dispara | `Protocol = None`: eventos precisam de protocolo. Use `On Socket Message`. |
| Socket fica em `Handshaking` e reconecta | O servidor não respondeu ao handshake, ou a resposta não foi classificada como resposta do método do handshake. |
| Socket para e não volta | Handshake recusado (400/401/403) ou `On Auth Lost`: faça login de novo e chame `Connect Socket`. |
| A conexão de um Editor Utility Widget some | Use `Create NetKit Connection` e guarde numa variável do widget. |
| Textura antiga continua aparecendo | O cache em disco usa a URL como chave. Mude a URL quando o conteúdo mudar, ou desligue `bUseDiskCache`. |

---

## 16. Limitações conhecidas

- Cada valor JSON em Blueprint é um objeto da engine. Isso é tranquilo para tráfego de aplicação (telas, cliques,
  comandos), mas para dezenas de mensagens por segundo use C++.
- `Apply Profile` não remove headers padrão que foram removidos do perfil; crie a conexão de novo nesse caso.
- WebSocket só com mensagens **JSON em texto**. Mensagens binárias e protocolos de texto com prefixo (como o
  Socket.IO) ainda não são suportados.
- Sem cache HTTP (`ETag`/`Cache-Control`) e sem lista de domínios permitidos.
- Sem gRPC e sem fluxo de login OAuth com navegador; o refresh de token existe só em C++.
