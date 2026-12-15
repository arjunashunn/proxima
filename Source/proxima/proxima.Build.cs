using UnrealBuildTool;

public class proxima : ModuleRules
{
	public proxima(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicIncludePaths.Add(ModuleDirectory);
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "HTTP", "Json", "JsonUtilities" });
		PrivateDependencyModuleNames.AddRange(new[] { "NavigationSystem", "RHI", "MoviePlayer", "Slate", "SlateCore" });
	}
}
