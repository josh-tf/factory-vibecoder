using UnrealBuildTool;

public class FactoryVibecoder : ModuleRules
{
    public FactoryVibecoder(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        // Same list as Hypermonitors: FactoryGame's public headers pull these in.
        PublicDependencyModuleNames.AddRange(new[] {
            "Core", "CoreUObject", "Engine", "FactoryGame", "SML", "AbstractInstance",
            "InputCore", "Slate", "SlateCore", "UMG", "NetCore", "PhysicsCore",
            "DeveloperSettings", "GeometryCollectionEngine", "AnimGraphRuntime", "AssetRegistry",
            "NavigationSystem", "AIModule", "GameplayTasks", "RenderCore", "CinematicCamera",
            "Foliage", "GameplayTags", "EnhancedInput"
        });
        // Ours: talking to the AI, and the screenshot that look() takes.
        PublicDependencyModuleNames.AddRange(new[] { "HTTP", "Json", "JsonUtilities", "ImageCore", "ImageWrapper", "RHI", "Projects" });
        // scripts/self-test.sh: the in-game checks (Private/SelfTest*.inl) are compiled into test builds only.
        bool SelfTest = System.Environment.GetEnvironmentVariable("FACTORYVIBECODER_SELFTEST") == "1";
        PrivateDefinitions.Add("FACTORYVIBECODER_SELFTEST=" + (SelfTest ? "1" : "0"));
    }
}
