using UnrealBuildTool;

public class NetKit : ModuleRules
{
	public NetKit(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine",
			"Json",
			// FJsonObjectConverter (JSON <-> USTRUCT), used by NetKitJson.h templates.
			"JsonUtilities",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"HTTP",
			"WebSockets",
			"ImageWrapper",
			"ImageCore",
		});
	}
}
