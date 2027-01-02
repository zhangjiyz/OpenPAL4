#include "core/combat/combat_runtime_owner.h"
#include "core/combat/combat_start_owner.h"
#include "core/combat/runtime.h"
#include "core/session/state_registry.h"
#include <tinyxml.h>

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}

template<class F> void Reject(F&& action) {
    bool rejected{};
    try { action(); }
    catch (const std::logic_error&) { rejected = true; }
    Check(rejected, "invalid repeated Combat Start was not rejected");
}

struct Services final : pal4::ICombatSystemColdRuntime,
                        pal4::ICombatSystemStartServices,
                        pal4::ICombatSceneServices,
                        pal4::ICombatSceneFrameRuntime,
                        pal4::ICombatSystemFrameRenderer,
                        pal4::ICombatSceneUpdateServices,
                        pal4::portable::ICombatStateReadiness {
    static constexpr std::uint32_t kSystem = 0x2000u;
    static constexpr std::uint64_t kGeneration = 0x12345678u;

    std::vector<std::string> calls;
    bool cold{}, registered{true}, fail_setup{}, fail_load{};
    bool has_config_child{true};
    std::uint32_t assigned_config{}, collection_resets{}, world_loads{};
    std::uint32_t created_config{};std::int32_t created_count{};
    std::string expected_scene{"M01"};

    void WriteByte(std::uint32_t address, std::uint8_t value) override {
        Check(address == kSystem + 517u && value == 1u,
              "original cold marker address and value");
        calls.emplace_back("cold-commit"); cold = true;
    }
    void LogInitialization(bool beginning) override {
        calls.emplace_back(beginning ? "cold-begin" : "cold-end");
    }
    std::uint32_t LogInitialized() override { return 0u; }
    void GetSkillSystem() override { calls.emplace_back("skill"); }
    void LoadTranslator(std::uint32_t translator, std::string_view path) override {
        Check(translator == kSystem + 380u &&
              path == "gamedata\\database\\combatDb.db",
              "original translator child and package path");
        calls.emplace_back("platform-translator");
    }
    std::uint32_t GetConsole() override { return 7u; }
    void SubscribeConsoleEvents(std::uint32_t console) override {
        Check(console == 7u, "cold console owner");
    }
    void InitializeMatFx(std::uint32_t owner) override {
        Check(owner == kSystem, "cold MatFX owner");
    }

    void InitializeRequest(std::uint32_t) override { calls.emplace_back("request"); }
    std::int32_t ConfigChildCount(std::uint32_t config) override {
        Check(config == assigned_config, "state-owned Combat request reaches Start");
        calls.emplace_back("config"); return has_config_child ? 1 : 0;
    }
    std::optional<std::string> FindAttributeString(
        std::uint32_t, std::string_view key) override {
        if (key == "CombatScene") return "M01";
        if (key == "CombatArea") return "M01";
        return std::nullopt;
    }
    std::int32_t GetConfigInt(std::uint32_t, std::string_view,
                              std::int32_t fallback) override { return fallback; }
    bool ColdInitialized() override { return cold; }
    void InitializeCold() override { throw std::logic_error("shared cold init was bypassed"); }
    void ResetCollections() override { ++collection_resets; calls.emplace_back("collections"); }
    void ClearRosters() override { calls.emplace_back("rosters"); }
    void ResetConsole() override { calls.emplace_back("console-reset"); }
    bool Inactive() override { return false; }
    void LoadWorld(std::string_view scene, std::string_view area) override {
        Check(scene == expected_scene && area == "M01", "Start world route");
        ++world_loads; calls.emplace_back("world");
        if (fail_load) throw std::runtime_error("injected world load failure");
    }
    void InitializeGameManager() override { calls.emplace_back("manager"); }
    void ShowUi() override { calls.emplace_back("start-ui"); }
    void CreateMonsters(std::uint32_t config, std::int32_t count) override {created_config=config;created_count=count;calls.emplace_back("monsters"); }
    void CreatePlayers() override { calls.emplace_back("players"); }
    bool HasPlayers() override { return true; }
    bool CommitReady(std::int32_t) override { calls.emplace_back("ready"); return true; }

    void EnableUi() override { calls.emplace_back("entry-ui"); }
    void HideConsole() override {}
    void HideScenarioDialog() override {}
    void CloseHint() override {}
    std::uint32_t GameFlag(std::uint32_t) override { return 1u; }
    void SetGameFlag(std::uint32_t, std::uint32_t) override {}
    std::uint32_t SavedFlag(std::uint32_t) override { return 1u; }
    void SetSavedFlag(std::uint32_t, std::uint32_t) override {}
    void AssignRequest(std::uint32_t document) override { assigned_config = document; }
    void SetupCamera() override {if(fail_setup)throw std::runtime_error("controlled camera failure");}
    bool ForceNormal() override { return true; }
    std::uint32_t ChoiceMode() override { return 0u; }
    void SetWaitingState() override {}
    void ShowChoice() override {}
    void ActivateCamera(bool) override {}
    std::uint8_t BeginCombat(std::uint32_t) override {
        throw std::logic_error("owner must connect BeginCombat to CombatSystemService");
    }
    void CloseCombatUi() override {}

    std::uint32_t ReadWord(std::uint32_t) override { return 1u; }
    std::uint32_t CombatSystem() override { return kSystem; }
    bool IsCombatSystemInactive(std::uint32_t) override { return false; }
    std::uint32_t ArenaManager() override { return 1u; }
    void ProcessArenaFrame(std::uint32_t, std::uint32_t) override {}
    void Render(std::uint32_t) override {}

    void AdvanceCombat(float) override {}
    void UpdateUI(double) override {}
    std::uint32_t State() override { return 0u; }
    bool Alternate() override { return false; }
    std::uint32_t Result() override { return 0u; }
    void CleanupScriptCache() override {}
    std::uint32_t ConstructXmlDocument() override { return 1u; }
    std::uint32_t DestroyXmlDocument(std::uint32_t) override { return 0u; }
    void WriteResult(std::uint32_t, std::uint32_t, bool) override {}
    void Transition(std::uint32_t, std::uint32_t) override {}

    void ValidateRegisteredCombatOwner(
        pal4::portable::CombatStateOwnerGeneration generation,
        std::uint32_t state_id) const override {
        if (!registered || generation != kGeneration || state_id != 3u)
            throw std::logic_error("unregistered Combat state");
    }
    bool IsRegisteredCombatOwner(
        pal4::portable::CombatStateOwnerGeneration generation,
        std::uint32_t state_id) const override {
        return registered && generation == kGeneration && state_id == 3u;
    }
};

void FailedWorldStartPreservesCause(const std::filesystem::path& game_data) {
    using namespace pal4::portable;
    struct Session final : ICombatStartSessionLifecycle {
        bool fail_clear{};
        unsigned binds{}, clears{}, leaves{};
        void BindWorldResources(const CombatWorldResources::Lease&) override { ++binds; }
        void ClearWorldResources() override {
            ++clears;
            if (fail_clear) throw std::logic_error("secondary lease cleanup failure");
        }
        void RetireAfterLeave() override { ++leaves; }
    };
    for (const bool fail_clear : {false, true}) {
        Session session;
        session.fail_clear = fail_clear;
        Services services;
        services.assigned_config = 0x5000u;
        services.fail_load = true;
        CombatRuntimeOwner owner(
            Services::kSystem, Services::kGeneration, game_data, services, services,
            services, services, services, services, services,
            [&] { return services.assigned_config; }, &session);
        bool original{};
        try { (void)owner.Start(services.assigned_config, 0u); }
        catch (const std::runtime_error& error) {
            original = std::string_view(error.what()) == "injected world load failure";
        }
        Check(original && services.world_loads == 1 && session.binds == 1 &&
              session.clears == 1 && session.leaves == 0,
              "world rollback masked original failure or violated session lifetime");
        Check(owner.WorldLoaded() == fail_clear,
              "world data must be released only after the session returns its lease");
    }
}

void RepeatedStartCannotDisturbActiveOwners(const std::filesystem::path& game_data) {
    Services services;
    pal4::portable::CombatRuntimeOwner owner(
        Services::kSystem, Services::kGeneration, game_data, services, services,
        services, services, services, services, services,
        [&] { return services.assigned_config; });

    Check(owner.Enter(Services::kGeneration, 1u, 0x5000u),
          "original PALIV_COMBAT Entry is accepted");
    Check(owner.StatePhase() ==
              pal4::portable::CombatStateLifecycleBridge::Phase::Active &&
          owner.WorldLoaded() && owner.TranslatorLoaded() &&
          owner.TranslationCount() == 229u && services.cold &&
          services.world_loads == 1u && services.collection_resets == 1u,
          "Entry runs cold init, real Start and CombatWorld package load");

    const auto calls = services.calls.size();
    const auto collections = services.collection_resets;
    Reject([&] { (void)owner.Start(services.assigned_config, 0u); });
    Reject([&] { (void)owner.StartAssignedRequest(2u); });
    Check(services.calls.size() == calls &&
          services.collection_resets == collections &&
          services.world_loads == 1u && owner.WorldLoaded() &&
          owner.TranslatorLoaded() && owner.TranslationCount() == 229u,
          "duplicate Start preserves active world, translator and platform owners");

    owner.Leave(Services::kGeneration, 1u);
    Check(!owner.WorldLoaded(), "Leave releases the owner's CombatWorld lease and data");
    services.registered = false;
    owner.Retire(Services::kGeneration);
    owner.ReleaseTranslator();
    Check(!owner.TranslatorLoaded(), "retirement ends translator ownership");
}

void MissingConfigChildCannotEnterCombat(const std::filesystem::path& game_data) {
    Services services;
    services.has_config_child = false;
    services.assigned_config = 0x5000u;
    pal4::portable::CombatRuntimeOwner owner(
        Services::kSystem, Services::kGeneration, game_data, services, services,
        services, services, services, services, services,
        [&] { return services.assigned_config; });

    Check(!owner.Start(services.assigned_config, 0u),
          "shared Start rejects a request without CombatParam children");
    Check(owner.StatePhase() ==
              pal4::portable::CombatStateLifecycleBridge::Phase::Ready &&
          !owner.WorldLoaded() && !owner.TranslatorLoaded() && !services.cold &&
          services.collection_resets == 0u && services.world_loads == 0u,
          "missing CombatParam is a Start rejection, not a ready or fake battle");

    const auto calls = services.calls.size();
    Reject([&] { (void)owner.Start(services.assigned_config, 0u); });
    Reject([&] { (void)owner.StartAssignedRequest(2u); });
    Check(services.calls.size() == calls && services.collection_resets == 0u &&
          services.world_loads == 0u,
          "repeated rejected Start cannot mutate platform collections");

    services.registered = false;
    owner.Retire(Services::kGeneration);
}
void ChapterRequestUsesStateOwnedXml() {
    using namespace pal4::portable;
    Services services;CombatRuntimeOwner* owner{};std::uint32_t temporary{};
    ChapterCombatRuntime request([]{return std::optional<std::int32_t>{1};},
        [](std::string_view value){return std::string(value);},[](std::uint32_t){},
        [&](std::uint32_t state,std::uint32_t handle){
            Check(state==3,"wrong Combat state");temporary=handle;
            Check(owner->Enter(Services::kGeneration,1,handle),"Entry rejected");
        });
    CombatRuntimeOwner runtime(Services::kSystem,Services::kGeneration,
        std::filesystem::temp_directory_path()/"pal4-combat-owner-no-assets",
        services,services,services,services,services,services,services,request);
    owner=&runtime;TiXmlElement document("CombatParam");
    document.SetAttribute("CombatScene","combatWorld");document.SetAttribute("CombatArea","M01");
    services.registered=false;Reject([&]{request.DispatchCombat(3,document);});
    Check(!request.AssignedRequest(),"readiness failure assigned request");
    services.registered=true;request.DispatchCombat(3,document);
    const auto assigned=request.AssignedRequest();
    Check(assigned && assigned!=temporary && services.assigned_config==0,
          "Entry did not copy XML into its state owner");
    bool expired=false;try{(void)request.Resolve(temporary);}catch(const std::out_of_range&){expired=true;}
    Check(expired && std::string(request.Resolve(assigned).Attribute("CombatArea"))=="M01",
          "temporary lifetime or copied request differs");
    Check(!runtime.WorldLoaded() && !runtime.TranslatorLoaded() && !services.cold,
          "empty XML unexpectedly started Combat");
    runtime.Leave(Services::kGeneration,1);request.ClearAssignedRequest();
    services.registered=false;runtime.Retire(Services::kGeneration);
}
void ChapterRequestStartsWithOriginalResources(const std::filesystem::path& game_data) {
    using namespace pal4::portable;
    Services services;services.expected_scene="combatWorld";CombatRuntimeOwner* owner{};
    ChapterCombatRuntime request([]{return std::optional<std::int32_t>{1};},
        [](std::string_view value){return std::string(value);},[](std::uint32_t){},
        [&](std::uint32_t,std::uint32_t handle){Check(owner->Enter(Services::kGeneration,1,handle),"Entry rejected");});
    CombatRuntimeOwner runtime(Services::kSystem,Services::kGeneration,game_data,
        services,services,services,services,services,services,services,request);owner=&runtime;
    TiXmlElement document("CombatParam");document.SetAttribute("CombatScene","combatWorld");
    document.SetAttribute("CombatArea","M01");document.SetAttribute("StartType",1);
    auto* monster=new TiXmlElement("CbMonster");monster->SetAttribute("MonsterId",2500);document.LinkEndChild(monster);
    request.DispatchCombat(3,document);
    Check(runtime.WorldLoaded() && runtime.TranslatorLoaded() && services.world_loads==1 &&
          services.created_config==request.AssignedRequest() && services.created_count==1 &&
          services.assigned_config==0,"actual assigned XML did not drive original-resource Start");
    runtime.Leave(Services::kGeneration,1);request.ClearAssignedRequest();
    services.registered=false;runtime.Retire(Services::kGeneration);runtime.ReleaseTranslator();
}
struct StateHost final : pal4::portable::IChapterStateHost {
    bool ready{true},cleanup_ready{true};
    void RegisterStateLabelCleanup(std::uint32_t) override{}
    void SetDefaultCursor() override{}
    void LogStateExchange(std::string_view,std::string_view,std::uint32_t) override{}
    std::uint32_t TimeGetTime() override{return 1;}
    void WriteGameStateWord(std::uint32_t,std::uint32_t) override{}
    void ValidateCombatServices() const override{if(!ready)throw std::logic_error("Combat services unavailable");}
    void ValidateCombatCleanup() const override{if(!cleanup_ready)throw std::logic_error("Combat cleanup incomplete");}
};
struct SceneState final : pal4::portable::IChapterState {
    unsigned entered{},left{};
    std::uint32_t Id() const noexcept override{return 1;}
    bool Enter(std::uint32_t,std::uint32_t) override{++entered;return true;}
    void Leave(std::uint32_t) override{++left;}
    std::uint32_t Update(float) override{return 0;}
    void Render(std::uint32_t) override{}
    bool NeedsLeave() const noexcept override{return entered>left;}
    bool CanRetire() const noexcept override{return true;}
};
struct ForeignReadiness final : pal4::portable::ICombatStateReadiness {
    std::uint64_t expected;
    explicit ForeignReadiness(std::uint64_t generation):expected(generation){}
    void ValidateRegisteredCombatOwner(std::uint64_t generation,std::uint32_t state) const override {
        if(generation!=expected || state!=3)throw std::logic_error("foreign readiness mismatch");
    }
    bool IsRegisteredCombatOwner(std::uint64_t,std::uint32_t) const override{return false;}
};
void RegisteredCombatUsesOriginalResources(const std::filesystem::path& game_data) {
    using namespace pal4::portable;
    StateHost state_host;ChapterStateRegistry states(state_host);
    auto scene=std::make_shared<SceneState>();(void)states.Register(scene);
    auto combat=std::make_shared<ChapterCombatState>(states,state_host);
    const auto generation=states.Register(combat);combat->Prepare(generation);
    Services services;services.expected_scene="combatWorld";
    ChapterCombatRuntime request([&]{return states.CurrentStateId()?std::optional<std::int32_t>{static_cast<std::int32_t>(*states.CurrentStateId())}:std::nullopt;},
        [](std::string_view value){return std::string(value);},[](std::uint32_t){},
        [&](std::uint32_t state,std::uint32_t document){Check(states.Transition(state,document),"registered Combat dispatch failed");});
    CombatRuntimeOwner owner(Services::kSystem,generation,game_data,*combat,services,services,services,services,services,services,request);
    combat->Bind(generation,owner);
    Check(states.Transition(1,0) && scene->entered==1,"initial scene state failed");
    TiXmlElement document("CombatParam");document.SetAttribute("CombatScene","combatWorld");
    document.SetAttribute("CombatArea","M01");auto* monster=new TiXmlElement("CbMonster");
    monster->SetAttribute("MonsterId",2500);document.LinkEndChild(monster);
    request.DispatchCombat(3,document);
    Check(states.CurrentStateId()==3 && owner.WorldLoaded() && owner.TranslatorLoaded() && scene->left==1 &&
          services.created_config==request.AssignedRequest(),"registered Combat state did not consume actual request");
    Check(states.Transition(1,0) && states.CurrentStateId()==1 && !owner.WorldLoaded() && scene->entered==2,
          "registered Combat Leave did not return to Scene");
    states.Shutdown();owner.Retire(generation);combat->Unbind();request.ClearAssignedRequest();owner.ReleaseTranslator();
}
void FailedRegisteredEntryRequiresCleanup() {
    using namespace pal4::portable;
    StateHost host;ChapterStateRegistry states(host);auto scene=std::make_shared<SceneState>();(void)states.Register(scene);
    auto combat=std::make_shared<ChapterCombatState>(states,host);const auto generation=states.Register(combat);combat->Prepare(generation);
    Services services;services.fail_setup=true;
    const auto no_assets=std::filesystem::temp_directory_path()/"pal4-combat-owner-no-assets";
    ForeignReadiness foreign_readiness(generation);
    CombatRuntimeOwner foreign(Services::kSystem,generation,no_assets,foreign_readiness,
        services,services,services,services,services,services,[]{return 1u;});
    bool rejected=false;try{combat->Bind(generation,foreign);}catch(const std::logic_error&){rejected=true;}
    Check(rejected && foreign.OwnerGeneration()==generation && !foreign.UsesReadiness(*combat),"foreign readiness owner accepted");
    foreign.Retire(generation);
    ForeignReadiness wrong_generation(generation+1);
    CombatRuntimeOwner wrong(Services::kSystem,generation+1,no_assets,wrong_generation,
        services,services,services,services,services,services,[]{return 1u;});
    rejected=false;try{combat->Bind(generation,wrong);}catch(const std::logic_error&){rejected=true;}
    Check(rejected,"foreign generation owner accepted");wrong.Retire(generation+1);
    ChapterCombatRuntime request([]{return std::optional<std::int32_t>{1};},
        [](std::string_view value){return std::string(value);},[](std::uint32_t){},
        [&](std::uint32_t id,std::uint32_t document){(void)states.Transition(id,document);});
    CombatRuntimeOwner owner(Services::kSystem,generation,std::filesystem::temp_directory_path()/"pal4-combat-owner-no-assets",
        *combat,services,services,services,services,services,services,request);
    combat->Bind(generation,owner);Check(states.Transition(1,0),"failed-entry Scene setup");
    TiXmlElement document("CombatParam");rejected=false;
    try{request.DispatchCombat(3,document);}catch(const std::runtime_error&){rejected=true;}
    Check(rejected && request.AssignedRequest() && scene->left==1,"failed Entry did not retain partial request");
    Check(states.Faulted() && states.CurrentStateId()==1 && combat->NeedsFaultCleanup() &&
          !combat->NeedsLeave(),"failed Combat entry was published or its pending cleanup was lost");
    rejected=false;try{states.Shutdown();}catch(const std::logic_error&){rejected=true;}
    Check(rejected,"failed Entry allowed premature state teardown");
    host.cleanup_ready=false;rejected=false;
    try{combat->AcknowledgeFaultCleanup();}catch(const std::logic_error&){rejected=true;}
    Check(rejected,"unverified partial cleanup accepted");
    request.ClearAssignedRequest();host.cleanup_ready=true;states.LeaveFaulted(1);
    if(combat->NeedsFaultCleanup())combat->AcknowledgeFaultCleanup();
    Check(!combat->NeedsFaultCleanup() && combat->CanRetire(),"verified rollback blocked shutdown");
    states.Shutdown();owner.Retire(generation);combat->Unbind();
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) {
            ChapterRequestUsesStateOwnedXml();
            FailedRegisteredEntryRequiresCleanup();
            MissingConfigChildCannotEnterCombat(
                std::filesystem::temp_directory_path() /
                "pal4-combat-owner-no-assets");
            std::cout << "SKIP original CPK/catalog branch: pass --original-gamedata <dir>\n";
            return 0;
        }
        if (argc != 3 || std::string(argv[1]) != "--original-gamedata")
            throw std::runtime_error("expected --original-gamedata <dir>");
        FailedWorldStartPreservesCause(std::filesystem::path(argv[2]));
        RepeatedStartCannotDisturbActiveOwners(std::filesystem::path(argv[2]));
        ChapterRequestStartsWithOriginalResources(std::filesystem::path(argv[2]));
        RegisteredCombatUsesOriginalResources(std::filesystem::path(argv[2]));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
