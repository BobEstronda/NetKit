#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleManager.h"

NETKIT_API DECLARE_LOG_CATEGORY_EXTERN(LogNetKit, Log, All);

class FNetKitModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};
