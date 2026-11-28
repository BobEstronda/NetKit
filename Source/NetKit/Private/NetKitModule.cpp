#include "NetKitModule.h"
#include "WebSocketsModule.h"

DEFINE_LOG_CATEGORY(LogNetKit);

void FNetKitModule::StartupModule()
{
	// The WebSockets module must be loaded before creating any socket.
	FModuleManager::LoadModuleChecked<FWebSocketsModule>(TEXT("WebSockets"));
}

void FNetKitModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FNetKitModule, NetKit)
