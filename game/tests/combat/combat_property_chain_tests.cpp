#include "core/characters/native_player_field_schema.h"
#include "core/combat/combat_actor_registry.h"
#include "core/combat/combat_monster_model.h"
#include "core/combat/combat_player_model.h"
#include "core/combat/combat_property_chain.h"
#include "core/characters/original_player_data.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace pal4::portable;
namespace {
void Check(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
struct Events final : ICombatLiveStatEvents {
    std::size_t changes{};
    void MirrorCurrentStat4(std::int32_t) override { ++changes; }
    void HealthStateChanged(std::int32_t, std::int32_t) override { ++changes; }
    void BecameAlive() override { ++changes; }
    void CurrentStatChanged(std::uint32_t, std::int32_t, std::int32_t) override { ++changes; }
};
std::size_t FieldIndex(const std::vector<pal4::NativePlayerBasicField>& fields,
                       std::string_view name) {
    const auto it = std::find_if(fields.begin(), fields.end(), [&](const auto& field) {
        return field.name == name;
    });
    if (it == fields.end()) throw std::runtime_error("missing event field in schema");
    return static_cast<std::size_t>(it - fields.begin());
}
std::size_t BindingIndex(const std::vector<pal4::ScriptBindingSpec>& fields,
                         std::string_view name) {
    const auto it = std::find_if(fields.begin(), fields.end(), [&](const auto& field) {
        return field.name == name;
    });
    if (it == fields.end()) throw std::runtime_error("missing event binding in schema");
    return static_cast<std::size_t>(it - fields.begin());
}
void CheckForward(const pal4::ScriptForwardResult& result) {
    Check(result.eax == 0u && !result.has_st0, "base notification did not preserve empty result");
}
}

int main(int argc, char** argv) {
    try {
        if (argc != 2) throw std::invalid_argument("expected original gamedata directory");
        const std::filesystem::path root(argv[1]);
        const auto database = ReadOriginalDatabasePackage(root);
        const auto combat_data = ReadOriginalCombatData(database);
        const auto player_data = ReadOriginalPlayerData(database);
        auto source = std::make_shared<ArenaSource>(root);
        PlayerRoster players;
        players.Prepare(player_data.roles, player_data.upgrades, [&](std::string_view model) {
            return source->ReadOriginalActorResource(
                "gamedata\\PALActor\\" + std::string(model) + "\\", model, {}, true);
        });

        Events events;
        const auto& slot = players.Slots()[0];
        CombatPlayerModel player(slot, {}, slot.role.Text("RA_MODEL"), events);
        CombatMonsterModel monster(combat_data, 2501, 0u);
        (void)monster.BindStats(events);
        CombatActorRegistry registry;
        const auto player_id = registry.Register(player);
        const auto monster_id = registry.Register(monster);

        const auto basic = pal4::NativePlayerBasicFieldSchema::Build();
        const auto bindings = pal4::NativePlayerFieldSchema::ScriptBindings();
        const std::array<std::uint32_t, 4u> arguments{11u, 12u, 13u, 14u};
        {
            CombatPropertyChainOwner player_chain(registry, player_id);
            CombatPropertyChainOwner monster_chain(registry, monster_id);
            Check(registry.BorrowCount(player_id) == 1u && registry.BorrowCount(monster_id) == 1u,
                  "property owner did not lease actual actors");
            Check(player_chain.ActorImage() != 0u && monster_chain.ActorImage() != 0u &&
                  player_chain.PropertyRoot() != 0u && monster_chain.PropertyRoot() != 0u,
                  "actual actor did not receive a property root");
            Check(player_chain.PropertyCount() == 9 && monster_chain.PropertyCount() == 9,
                  "constructor-created base property count differs");
            const auto verify_state_queries = [](const CombatPropertyChainOwner& chain,
                                                 const PlayerActorState& state) {
                Check(chain.Query244() == state.current[74] &&
                      chain.Query252() == state.current[75] &&
                      chain.Query268() == state.current[77] &&
                      chain.QueryActionState() == state.current[80],
                      "property state virtuals diverged from live actor image");
            };
            verify_state_queries(player_chain, player.ActorState());
            verify_state_queries(monster_chain, monster.ActorState());
            Check(slot.combat_source.State().current[83]==0xffffffffu &&
                  slot.combat_source.State().base[83]==0xffffffffu &&
                  player.CurrentPropertyWord(83u)==0u && player.BasePropertyWord(83u)==0u &&
                  player_chain.QueryAiType()==0u,
                  "Player Combat entry did not initialize both AI words independently of Scene");
            player.SetBasePropertyWord(83u,17u);
            Check(player_chain.QueryAiType()==0u, "AI query bypassed the current Player word");
            (void)player.RebuildStats();
            Check(player_chain.QueryAiType()==17u, "AI query overwrote a later gameplay change");
            player.SetBasePropertyWord(83u,0u);
            (void)player.RebuildStats();
            Check(player_chain.QueryAiType()==0u &&
                  monster_chain.QueryAiType()==monster.ActorState().current[83u],
                  "AI lookup after rebuild changed the Monster or lost the Player default");
            const auto* ai_type=monster.InitialProperties().Find("AI_TYPE");
            Check(ai_type && std::holds_alternative<std::uint32_t>(*ai_type) &&
                  monster_chain.QueryAiType()==std::get<std::uint32_t>(*ai_type),
                  "Monster AI type differs from original record");
            Check(player_chain.QueryAttackFactor(4u)==std::bit_cast<float>(player.ActorState().current[65u]) &&
                  monster_chain.QueryAttackFactor(4u)==std::bit_cast<float>(monster.ActorState().current[65u]),
                  "base attack factor differs from live actor image");
            CheckForward(player_chain.Forward28(player_id, std::span(arguments).first(1)));
            CheckForward(monster_chain.Forward32(monster_id, std::span(arguments).first(1)));
            CheckForward(player_chain.Forward96(player_id, arguments));
            CheckForward(player_chain.Forward100(player_id, arguments));
            CheckForward(player_chain.Forward104(player_id, arguments));
            CheckForward(player_chain.Forward108(player_id, arguments));
            player_chain.ClearPrimaryStatuses();
            Check(player_chain.PropertyCount()==9 && player_chain.AllowsAction(0),
                  "primary status cleanup did not restore the owned base property");
            player_chain.ClearPrimaryStatuses();

            const auto water = FieldIndex(basic, "EASA_WATER_IMMUNITY");
            const auto water_offset = (basic[water].slot_offset - 0x658u) / 4u;
            const auto monster_state = monster.ActorState();
            const auto* water_source = monster.InitialProperties().Find("EASA_WATER_IMMUNITY");
            Check(water_source != nullptr, "original Monster water-immunity field missing");
            const auto expected_water = basic[water].type == 2u
                ? std::get<float>(*water_source)
                : static_cast<float>(std::get<std::uint32_t>(*water_source));
            Check((basic[water].type == 2u
                  ? std::bit_cast<float>(monster_state.current[water_offset])
                  : static_cast<float>(std::bit_cast<std::int32_t>(monster_state.current[water_offset]))) ==
                  expected_water,
                  "Monster model did not retain original water-immunity property");
            Check(monster_chain.ReadEventAttribute(monster_id,
                  1000u + static_cast<std::uint32_t>(water)) == expected_water,
                  "water-immunity query did not read actual Monster model state");

            const auto hp = FieldIndex(basic, "CA_HP");
            Check(monster_chain.ReadEventAttribute(monster_id,
                  1000u + static_cast<std::uint32_t>(hp)) ==
                  static_cast<float>(monster.CurrentStat(7u)),
                  "CA_HP query did not read actual Monster current HP");
            const auto mp = FieldIndex(basic, "CA_MP");
            Check(player_chain.ReadEventAttribute(player_id,
                  1000u + static_cast<std::uint32_t>(mp)) ==
                  static_cast<float>(player.CurrentStat(9u)),
                  "CA_MP query did not read actual Player current MP");
            const auto rage=FieldIndex(basic,"CA_RAGE");
            const auto rage_token=2000u+static_cast<std::uint32_t>(BindingIndex(bindings,"CA_RAGE"));
            for(auto* chain:{&player_chain,&monster_chain}) {
                const auto id=chain->ActorId();
                Check(chain->WriteEventAttribute(id,rage_token,std::bit_cast<std::uint32_t>(27.75f))==27 &&
                      chain->QueryCurrentStat(8u)==27u &&
                      chain->ReadEventAttribute(id,1000u+static_cast<std::uint32_t>(rage))==27.f,
                      "CA_RAGE did not update and read live current rage");
                Check(chain->WriteEventAttribute(id,rage_token,std::bit_cast<std::uint32_t>(150.f))==100 &&
                      chain->QueryCurrentStat(8u)==100u,
                      "CA_RAGE did not use original current-rage clamp");
            }
            const auto east_f=2000u+static_cast<std::uint32_t>(BindingIndex(bindings,"EAST_F"));
            for(auto* chain:{&player_chain,&monster_chain}) {
                unsigned changes=0,cleans=0;
                const auto write=[&](float value){return chain->WriteEventAttribute(chain->ActorId(),east_f,
                    std::bit_cast<std::uint32_t>(value),[&](std::uint32_t group){
                        Check(group==44u && chain->QueryStatus(5u)==0u,"EAST_F cleanup order");++cleans;
                    },{},[&](std::uint32_t group,std::int32_t,std::int32_t current){
                        Check(group==5u && chain->QueryStatus(5u)==static_cast<std::uint32_t>(current),"EAST_F event state");++changes;
                    });};
                Check(write(1.f)==1 && chain->QueryStatus(5u)==1u && chain->HasOnlyBase(),"EAST_F activation");
                Check(write(1.f)==1 && changes==1u,"unchanged EAST_F sent notification");
                Check(write(2.f)==1 && changes==2u,"invalid EAST_F must preserve state but notify");
                Check(write(0.f)==0 && changes==3u && cleans==1u && chain->HasOnlyBase(),"EAST_F clear");
            }
            const auto speed_binding=BindingIndex(bindings,"CA_SPEED");
            const auto speed_before=std::bit_cast<std::int32_t>(monster.CurrentPropertyWord(6u));
            unsigned speed_events=0;
            const auto speed_result=monster_chain.WriteEventAttribute(monster_id,2000u+static_cast<std::uint32_t>(speed_binding),
                std::bit_cast<std::uint32_t>(17.75f),{},[&](std::uint32_t index,std::int32_t old_value,std::int32_t new_value){
                    Check(index==5u && old_value==speed_before && new_value==17,"speed event payload mismatch");++speed_events;
                });
            Check(speed_result==17 && monster.CurrentPropertyWord(6u)==17u && speed_events==(speed_before==17?0u:1u),
                  "CA_SPEED did not update live Monster parameter and event");
            monster.SetParameterRaw(5u,std::bit_cast<std::uint32_t>(speed_before));
            const auto toughness_token=2000u+static_cast<std::uint32_t>(BindingIndex(bindings,"CA_TOUGHNESS"));
            for(auto* chain:{&player_chain,&monster_chain}) {
                const auto previous=std::bit_cast<std::int32_t>(chain->QueryStat(4u));
                const auto target=previous==17 ? 18 : 17;
                const auto bits=std::bit_cast<std::uint32_t>(static_cast<float>(target)+0.75f);
                unsigned changes=0;
                const auto notify=[&](std::uint32_t index,std::int32_t old_value,std::int32_t new_value){
                    Check(index==4u && old_value==previous && new_value==target,"toughness event payload mismatch");
                    ++changes;
                };
                Check(chain->WriteEventAttribute(chain->ActorId(),toughness_token,bits,{},notify)==target &&
                      chain->QueryStat(4u)==static_cast<std::uint32_t>(target) && changes==1u,
                      "CA_TOUGHNESS did not update the live model");
                Check(chain->WriteEventAttribute(chain->ActorId(),toughness_token,bits,{},notify)==target && changes==1u,
                      "unchanged CA_TOUGHNESS emitted a spurious event");
            }
            // H_TM05.2 writes EAST_I through its script token (not a BASIC offset).
            const auto east_i = 2000u + static_cast<std::uint32_t>(BindingIndex(bindings, "EAST_I"));
            for (auto* chain : {&player_chain, &monster_chain}) {
                const auto ai = chain->QueryAiType();
                unsigned changes{}, cleanups{};
                const auto write = [&](float value) {
                    return chain->WriteEventAttribute(chain->ActorId(), east_i,
                        std::bit_cast<std::uint32_t>(value), [&](std::uint32_t group) {
                            Check(group == 47u && chain->QueryStatus(8u) == 0u, "EAST_I cleanup order");
                            ++cleanups;
                        }, {}, [&](std::uint32_t index, std::int32_t, std::int32_t current) {
                            Check(index == 8u && chain->QueryStatus(8u) == static_cast<std::uint32_t>(current),
                                  "EAST_I event did not observe the updated state");
                            ++changes;
                        });
                };
                for (int variant = 1; variant <= 5; ++variant)
                    Check(write(static_cast<float>(variant) + 0.75f) == variant &&
                          chain->PropertyCount() == 8 && chain->QueryAiType() == ai,
                          "EAST_I variant lost its group or changed AI");
                Check(write(5.0f) == 5 && changes == 5u, "duplicate EAST_I emitted a change");
                Check(write(6.0f) == 5 && changes == 6u, "invalid EAST_I replaced a valid state");
                Check(chain->SetPrimaryStatus(2u, {}) == 2u, "EAST_I overlay setup failed");
                Check(write(0.0f) == 0 && cleanups == 1u && changes == 7u &&
                      chain->PropertyCount() == 1 && chain->Query244() == 2u,
                      "EAST_I cleanup removed another status group");
                Check(chain->SetPrimaryStatus(0u, [](std::uint32_t){}) == 0u && chain->HasOnlyBase(),
                      "EAST_I cleanup left a stale wrapper");
            }
            const auto hp_binding = BindingIndex(bindings, "CA_HP");
            const auto mp_binding = BindingIndex(bindings, "CA_MP");
            const auto hp_result = monster_chain.WriteEventAttribute(
                monster_id, 2000u + static_cast<std::uint32_t>(hp_binding),
                std::bit_cast<std::uint32_t>(17.75f));
            Check(hp_result == 17 && monster.CurrentStat(7u) == 17,
                  "CA_HP setter bypassed native float-to-int conversion/model health path");
            const auto mp_result = monster_chain.WriteEventAttribute(
                monster_id, 2000u + static_cast<std::uint32_t>(mp_binding),
                std::bit_cast<std::uint32_t>(5.75f));
            Check(mp_result == 5 && monster.CurrentStat(9u) == 5,
                  "CA_MP cost setter did not update actual Monster MP");
            const auto player_hp = player_chain.WriteEventAttribute(
                player_id, 2000u + static_cast<std::uint32_t>(hp_binding),
                std::bit_cast<std::uint32_t>(81.75f));
            const auto player_mp = player_chain.WriteEventAttribute(
                player_id, 2000u + static_cast<std::uint32_t>(mp_binding),
                std::bit_cast<std::uint32_t>(4.75f));
            Check(player_hp == 81 && player.CurrentStat(7u) == 81 &&
                  player_mp == 4 && player.CurrentStat(9u) == 4,
                  "Player HP/MP event setters bypassed the real model");
            Check(events.changes >= 2u, "stat writes bypassed actual model events");
            const auto state_word = player_chain.ReadActorStateWord(player_id, 2u);
            Check(state_word == player.ActorState().current[63u],
                  "native actor scalar did not map to the modeled current word");
            player_chain.WriteActorStateWord(player_id, 2u, state_word);
            bool unsupported_write = false;
            try { player_chain.WriteActorStateWord(player_id, 2u, state_word ^ 1u); }
            catch (const std::logic_error&) { unsupported_write = true; }
            Check(unsupported_write, "unmodeled actor-state mutation was accepted");

            for (auto* chain : {&player_chain, &monster_chain}) {
                unsigned cleanups{};
                auto cleanup = [&](std::uint32_t group) {
                    Check(group == 40u && chain->Query244() == 0u,
                          "EAST_B clear did not reset state before cleaning the conditional skills");
                    ++cleanups;
                };
                const auto base = chain->PropertyRoot();
                Check(chain->SetPrimaryStatus(1u, cleanup) == 1u &&
                      chain->Query244() == 1u && !chain->AllowsAction(0),
                      "EAST_B write did not bind the real blocking status");
                Check(chain->SetPrimaryStatus(2u, cleanup) == 2u &&
                      chain->AllowsAction(0) && !chain->AllowsCommand(1, 3),
                      "EAST_B replacement did not install the new command filter");
                Check(chain->SetPrimaryStatus(6u, cleanup) == 6u &&
                      chain->AllowsAction(0) && chain->AllowsCommand(1, 3) &&
                      chain->QueryAiType() == 99u,
                      "EAST_B6 did not forward the original action and command checks");
                Check(chain->SetPrimaryStatus(7u, cleanup) == 6u && cleanups == 0u,
                      "out-of-range EAST_B write replaced an active status");
                Check(chain->SetPrimaryStatus(0u, cleanup) == 0u &&
                      chain->Query244() == 0u && chain->PropertyRoot() == base &&
                      cleanups == 1u,
                      "EAST_B clear did not restore the original owned property");
            }

            // Original group-2 variant 4: 12-byte vtable 846EF0, whose
            // slot +12 is 7DE480 (false). Test both the root and an outer B
            // wrapper; use real actor status writes and conditional cleanup.
            for (auto* chain : {&player_chain, &monster_chain}) {
                const auto base = chain->PropertyRoot();
                const auto base_ai_type = chain->QueryAiType();
                Check(chain->Query252()==0u && chain->AllowsDamage(0),
                      "EAST_C4 fixture must begin with an unblocked base");
                unsigned cleanups{};
                std::vector<std::array<std::uint32_t,2>> changes;
                const auto clear_c=[&](std::uint32_t group){
                    Check(group==41u && chain->Query252()==0u,
                          "EAST_C4 cleanup must see zero and event group 41");
                    ++cleanups;
                };
                const auto notify=[&](std::uint32_t old_value,std::uint32_t value){
                    changes.push_back({old_value,value});
                };
                Check(chain->SetSecondaryStatus(4u,clear_c,notify)==4u &&
                      chain->Query252()==4u && chain->PropertyCount()==2 &&
                      !chain->AllowsDamage(0) && !chain->AllowsDamage(9) &&
                      chain->QueryAiType()==base_ai_type,
                      "root EAST_C4 did not block virtual slot 12");
                (void)chain->CreateStatus(1u,2u);
                Check(chain->PropertyCount()==1 && !chain->AllowsDamage(0) &&
                      chain->QueryAiType()==base_ai_type,
                      "EAST_C4 slot 12 bypassed an outer EAST_B2 wrapper");
                Check(chain->SetSecondaryStatus(5u,clear_c,notify)==5u &&
                      chain->Query252()==5u && chain->AllowsDamage(0) &&
                      chain->QueryAiType()==base_ai_type,
                      "EAST_C4 replacement did not restore slot 12 forwarding");
                Check(chain->SetSecondaryStatus(0u,clear_c,notify)==0u &&
                      chain->Query252()==0u && chain->PropertyCount()==1 &&
                      chain->AllowsDamage(0) && cleanups==1u,
                      "clearing EAST_C4 replacement removed or blocked another status group");
                Check(changes==std::vector<std::array<std::uint32_t,2>>{{0u,4u},{4u,5u},{5u,0u}},
                      "EAST_C4 state-change notification sequence differs");
                chain->ResetStatusGroup(1u);
                Check(chain->PropertyRoot()==base,"EAST_C4 lifecycle did not restore original root");
            }

            // Original C3 receives slot-40 Magic under a possible outer B
            // wrapper, emits immunity before arming, then consumes exactly
            // one HP write. Both players and monsters use their live models.
            for (const auto [chain, actor_id] : {
                    std::pair{&player_chain, player_id}, std::pair{&monster_chain, monster_id}}) {
                const auto base=chain->PropertyRoot();
                const auto original_hp=std::bit_cast<std::int32_t>(chain->QueryCurrentStat(7u));
                const auto original_mp=std::bit_cast<std::int32_t>(chain->QueryCurrentStat(9u));
                Check(original_hp>=8 && original_mp>=2, "EAST_C3 live actor fixture has insufficient HP/MP");
                unsigned cleanups{},immune_events{};
                const auto cleanup=[&](std::uint32_t group){Check(group==41u && chain->Query252()==0u,
                    "EAST_C3 cleanup order or group");++cleanups;};
                Check(chain->SetSecondaryStatus(3u,cleanup,{})==3u && chain->Query252()==3u,
                      "EAST_C3 did not attach to the actual actor");
                (void)chain->CreateStatus(1u,2u);
                const std::array<std::uint32_t,2> received{chain->ActorImage(),123u};
                bool rejected_foreign=false;
                try {
                    (void)chain->Forward40(actor_id==player_id ? monster_id : player_id, received,
                                           [&]{++immune_events;});
                } catch(const std::out_of_range&) { rejected_foreign=true; }
                Check(rejected_foreign && immune_events==0u,"EAST_C3 accepted a foreign target");
                (void)chain->Forward40(actor_id,received,[&]{
                    ++immune_events;
                    Check(chain->Query252()==3u,"immunity routed to the wrong actor or status");
                    // A non-HP mutation during the observer must not arm or
                    // consume the gate. The HP write below proves dispatch
                    // happens before the new source has been installed.
                    Check(chain->SetCurrentStat(9u,original_mp-1)==original_mp-1,
                          "EAST_C3 suppressed non-HP stat during notification");
                    Check(chain->SetCurrentStat(7u,original_hp-1)==original_hp-1,
                          "EAST_C3 armed before its immunity event returned");
                });
                Check(immune_events==1u &&
                      std::bit_cast<std::int32_t>(chain->QueryCurrentStat(7u))==original_hp-1,
                      "EAST_C3 did not synchronously notify the defender");
                Check(chain->SetCurrentStat(9u,original_mp-2)==original_mp-2,
                      "EAST_C3 blocked non-HP write or consumed its pending source");
                Check(chain->SetCurrentStat(7u,original_hp-3)==0 &&
                      std::bit_cast<std::int32_t>(chain->QueryCurrentStat(7u))==original_hp-1,
                      "EAST_C3 did not consume and block its first HP write");
                Check(chain->SetCurrentStat(7u,original_hp-3)==original_hp-3,
                      "EAST_C3 blocked the next HP write after consuming the source");
                const std::array<std::uint32_t,2> zero_source{chain->ActorImage(),0u};
                (void)chain->Forward40(actor_id,zero_source,[&]{++immune_events;});
                Check(immune_events==2u && chain->SetCurrentStat(7u,original_hp-4)==original_hp-4,
                      "zero source armed EAST_C3 or suppressed its event");
                (void)chain->Forward40(actor_id,received,[&]{++immune_events;});
                Check(chain->SetSecondaryStatus(5u,cleanup,{})==5u &&
                      chain->SetCurrentStat(7u,original_hp-5)==original_hp-5,
                      "replacing EAST_C3 retained its pending HP gate");
                Check(chain->SetSecondaryStatus(0u,cleanup,{})==0u && cleanups==1u &&
                      chain->Query252()==0u && chain->PropertyCount()==1,
                      "EAST_C3 cleanup lost another property group");
                chain->ResetStatusGroup(1u);
                Check(chain->PropertyRoot()==base,"EAST_C3 cleanup leaked its status wrapper");
                (void)chain->SetCurrentStat(7u,original_hp);
                (void)chain->SetCurrentStat(9u,original_mp);
            }

            // C2 (vtable 8463F0) uses the same 56DB50/56DBB0 one-shot
            // immunity gate as C3, but attaches it to normal-attack slot 36,
            // not Magic slot 40. Exercise both actual actor implementations.
            for (const auto [chain, actor_id] : {
                    std::pair{&player_chain, player_id}, std::pair{&monster_chain, monster_id}}) {
                const auto base=chain->PropertyRoot();
                const auto hp=std::bit_cast<std::int32_t>(chain->QueryCurrentStat(7u));
                const auto mp=std::bit_cast<std::int32_t>(chain->QueryCurrentStat(9u));
                Check(hp>=8 && mp>=2,"EAST_C2 live actor fixture has insufficient HP/MP");
                unsigned cleanups{},immunity_events{};
                const auto cleanup=[&](std::uint32_t group){
                    Check(group==41u && chain->Query252()==0u,"EAST_C2 cleanup order/group");++cleanups;
                };
                Check(chain->SetSecondaryStatus(2u,cleanup,{})==2u && chain->Query252()==2u,
                      "EAST_C2 was not installed on the live actor");
                (void)chain->CreateStatus(1u,2u);
                const std::array<std::uint32_t,2> received{chain->ActorImage(),123u};
                // Magic +40 must not arm C2 or dispatch the normal event.
                (void)chain->Forward40(actor_id,received,[&]{++immunity_events;});
                Check(immunity_events==0u && chain->SetCurrentStat(7u,hp-1)==hp-1,
                      "EAST_C2 incorrectly armed on Magic slot 40");
                (void)chain->Forward36(actor_id,received,[&]{
                    ++immunity_events;
                    Check(chain->SetCurrentStat(7u,hp-2)==hp-2,
                          "EAST_C2 armed before immunity event completed");
                });
                Check(immunity_events==1u && chain->SetCurrentStat(9u,mp-1)==mp-1,
                      "EAST_C2 notification or non-HP forwarding failed");
                Check(chain->SetCurrentStat(7u,hp-3)==0 &&
                      std::bit_cast<std::int32_t>(chain->QueryCurrentStat(7u))==hp-2,
                      "EAST_C2 did not block exactly one HP write");
                Check(chain->SetCurrentStat(7u,hp-3)==hp-3,
                      "EAST_C2 incorrectly blocked a second HP write");
                const std::array<std::uint32_t,2> zero_source{chain->ActorImage(),0u};
                (void)chain->Forward36(actor_id,zero_source,[&]{++immunity_events;});
                Check(immunity_events==2u && chain->SetCurrentStat(7u,hp-4)==hp-4,
                      "EAST_C2 zero source suppressed event or armed gate");
                Check(chain->SetSecondaryStatus(0u,cleanup,{})==0u && cleanups==1u &&
                      chain->PropertyCount()==1,"EAST_C2 cleanup lost another group");
                chain->ResetStatusGroup(1u);
                Check(chain->PropertyRoot()==base,"EAST_C2 wrapper not retired");
                (void)chain->SetCurrentStat(7u,hp);
                (void)chain->SetCurrentStat(9u,mp);
            }

            // The original 15101 stunt reaches 17108 through 17107's
            // outcome table. 17108 writes the EAST_C5 wrapper via event 41.
            const auto& stunt=combat_data.stunt.at(15101);
            const auto& source_17107=combat_data.skills.at(17107);
            const auto& source_17108=combat_data.skills.at(17108);
            const auto word=[](const auto& row,const char* key){return std::get<std::uint32_t>(*row.Find(key));};
            const auto param=[](const auto& row,const std::string& key){return std::get<float>(*row.Find(key));};
            bool has_outcome=false;
            for(unsigned i=2;i<=9;++i)has_outcome|=param(source_17107,"SKILL_PARAM_"+std::to_string(i))==17108.f;
            Check(word(stunt,"ATTACHED_SKILL")==17107u && word(source_17107,"FUNCTION")==9000u &&
                  has_outcome && word(source_17108,"EXIST_TIME")==1u && word(source_17108,"FUNCTION")==9100u &&
                  param(source_17108,"SKILL_PARAM_4")==41.f && param(source_17108,"SKILL_PARAM_5")==5.f &&
                  param(source_17108,"SKILL_PARAM_6")==2.f,"original 17107/17108 status linkage changed");
            const auto original_root=monster_chain.PropertyRoot();
            unsigned status_clears{};
            const auto clear_c=[&](auto event){Check(event==41u,"EAST_C cleared the wrong conditional list");++status_clears;};
            Check(monster_chain.SetSecondaryStatus(5u,clear_c,{})==5u &&
                  monster_chain.Query252()==5u && monster_chain.PropertyCount()==2,"EAST_C5 wasn't applied");
            const auto hp_before_status_probe=monster.CurrentStat(7u);
            Check(hp_before_status_probe>=8,"original monster HP fixture is too small");
            const auto middle=hp_before_status_probe/2;
            (void)monster_chain.SetCurrentStat(7u,middle);
            Check(monster.CurrentStat(7u)==middle,"unarmed EAST_C5 altered a normal HP write");
            auto trigger=arguments;trigger[3]=9115u;
            CheckForward(monster_chain.Forward104(monster_id,trigger));
            (void)monster_chain.SetCurrentStat(7u,middle-1);
            Check(monster.CurrentStat(7u)==middle-1,"unrelated skill armed EAST_C5");
            (void)monster_chain.CreateStatus(1u,1u);
            trigger[3]=9116u;
            CheckForward(monster_chain.Forward104(monster_id,trigger));
            player.SetDebugOneHitKill(true);
            (void)monster_chain.AddAttackHealth(player_id,-2);
            player.SetDebugOneHitKill(false);
            Check(monster.CurrentStat(7u)==middle+1,"armed EAST_C5 did not reflect HP loss through a covering EAST_B node");
            CheckForward(monster_chain.Forward108(monster_id,trigger));
            (void)monster_chain.SetCurrentStat(7u,middle-3);
            Check(monster.CurrentStat(7u)==middle-3,"slot 108 did not clear EAST_C5 reaction");
            Check(monster_chain.SetSecondaryStatus(0u,clear_c,{})==0u && status_clears==1 &&
                  monster_chain.PropertyCount()==1,"EAST_C clear incorrectly retired another status group");
            monster_chain.ResetStatusGroup(1u);
            Check(monster_chain.PropertyRoot()==original_root,"EAST_C5 did not restore original terminal ownership");
            (void)monster_chain.SetCurrentStat(7u,hp_before_status_probe);

            (void)player_chain.CreateStatus(1u, 1u);
            verify_state_queries(player_chain, player.ActorState());
            Check(player_chain.QueryStat(1u)==player.ActorState().current[2u] && player_chain.QueryStat(8u)==8u,
                  "status chain did not forward indexed stat query");
            Check(player_chain.QueryCurrentStat(7u)==std::bit_cast<std::uint32_t>(player.CurrentStat(7u)),
                  "status chain did not forward current HP query");
            Check(player_chain.AllowsNormalAttack() && player_chain.AllowsDamage(0),
                  "normal attack property gates did not traverse the owned chain");
            Check(!player_chain.AllowsAction(0) && player_chain.AllowsCommand(1, 3) &&
                  player_chain.PropertyCount() == 1,
                  "EAST_B1 status did not use native action/count slots");
            (void)player_chain.CreateStatus(1u, 2u);
            verify_state_queries(player_chain, player.ActorState());
            Check(player_chain.AllowsAction(0) && !player_chain.AllowsCommand(1, 3) &&
                  player_chain.AllowsCommand(1, 2),
                  "EAST_B2 status did not use native command filter");
            (void)player_chain.CreateStatus(1u, 3u);
            verify_state_queries(player_chain, player.ActorState());
            Check(player_chain.AllowsAction(0) && !player_chain.AllowsCommand(1, 2) &&
                  player_chain.AllowsCommand(1, 3),
                  "EAST_B3 status did not use native command filter");
            (void)player_chain.CreateStatus(1u, 4u);
            verify_state_queries(player_chain, player.ActorState());
            Check(player_chain.QueryAiType()==0u,
                  "stacked status chain did not forward the effective Player AI type");
            Check(player_chain.QueryAttackFactor(4u)==std::bit_cast<float>(player.ActorState().current[65u]),
                  "stacked status chain did not forward attack factor");
            Check(player_chain.QueryStat(1u)==player.ActorState().current[2u],
                  "stacked status chain did not forward indexed stat query");
            Check(!player_chain.AllowsAction(0) && player_chain.AllowsCommand(1, 1),
                  "EAST_B4 status did not retain native action behavior");
            const auto monster_hp=monster.CurrentStat(7u),party_hp=player.CurrentStat(7u);
            Check(monster_hp>5 && party_hp>2 && !player.DebugOneHitKill(),"invalid one-hit fixture");
            Check(monster_chain.AddAttackHealth(player_id,-1)==monster_hp-1,"one-hit enabled by default");
            player.SetDebugOneHitKill(true);
            Check(monster_chain.AddAttackHealth(player_id,0)==monster_hp-1 &&
                  monster_chain.AddAttackHealth(player_id,1)==monster_hp,"one-hit affected zero damage or healing");
            Check(player_chain.AddAttackHealth(player_id,-1)==party_hp-1 &&
                  player_chain.AddAttackHealth(monster_id,-1)==party_hp-2,"one-hit affected the party");
            Check(monster_chain.AddAttackHealth(monster_id,-1)==monster_hp-1 &&
                  monster_chain.SetCurrentStat(7u,monster_hp-2)==monster_hp-2,"one-hit affected non-player damage or a script write");
            Check(monster_chain.SetSecondaryStatus(2u,clear_c,{})==2u,"one-hit barrier setup");
            const std::array<std::uint32_t,2> blocked{monster_chain.ActorImage(),player_chain.ActorImage()};
            (void)monster_chain.Forward36(monster_id,blocked,[]{});
            (void)monster_chain.AddAttackHealth(player_id,-1);
            Check(monster.CurrentStat(7u)==monster_hp-2,"one-hit bypassed the defensive barrier");
            (void)monster_chain.SetSecondaryStatus(0u,clear_c,{});
            player.SetDebugOneHitKill(false);
            Check(monster_chain.AddAttackHealth(player_id,-1)==monster_hp-3,"one-hit toggle failed to clear");
            player.SetDebugOneHitKill(true);
            Check(monster_chain.AddAttackHealth(player_id,-1)==0 && monster.CurrentStat(7u)==0,
                  "one-hit failed to finish a living monster");
            player.SetDebugOneHitKill(false);
            verify_state_queries(monster_chain, monster.ActorState());
            Check(monster_chain.Query268() == 3u, "state virtual did not observe live death state");
            const auto state_binding=BindingIndex(bindings,"EAST_E");
            unsigned cleaned{};
            const auto reset=monster_chain.WriteEventAttribute(monster_id,
                2000u+static_cast<std::uint32_t>(state_binding),std::bit_cast<std::uint32_t>(0.f),
                [&](std::uint32_t group){Check(group==43u && monster_chain.Query268()==0u,"conditional cleanup order/group differs");++cleaned;});
            Check(reset==0 && cleaned==1u && monster_chain.Query268()==0u,"health reset did not clean group43 exactly once");

            CheckForward(player_chain.Forward28(player_id, std::span(arguments).first(1)));
            CheckForward(player_chain.Forward32(player_id, std::span(arguments).first(1)));
            CheckForward(player_chain.Forward36(player_id, std::span(arguments).first(2)));
            CheckForward(player_chain.Forward40(player_id, std::span(arguments).first(2)));
            CheckForward(player_chain.Forward52(player_id, std::span(arguments).first(2)));
            CheckForward(player_chain.Forward56(player_id, std::span(arguments).first(2)));
            CheckForward(player_chain.Forward64(player_id, std::span(arguments).first(2)));
            CheckForward(player_chain.Forward68(player_id, std::span(arguments).first(3)));
            CheckForward(player_chain.Forward84(player_id, std::span(arguments).first(1)));
            CheckForward(player_chain.Forward88(player_id, std::span(arguments).first(1)));
            CheckForward(player_chain.Forward92(player_id, std::span(arguments).first(1)));
            CheckForward(player_chain.Forward104(player_id, arguments));
            CheckForward(player_chain.Forward108(player_id, arguments));
            bool unsupported = false;
            try { (void)monster_chain.CreateStatus(1u, 7u); }
            catch (const std::logic_error&) { unsupported = true; }
            Check(unsupported, "unsupported populated status variant was accepted");
            unsupported = false;
            try { (void)player_chain.Forward104(monster_id, arguments); }
            catch (const std::out_of_range&) { unsupported = true; }
            Check(unsupported, "property chain dispatched for a foreign actor");
            bool argument_error = false;
            try { (void)monster_chain.Forward108(monster_id, std::span(arguments).first(3)); }
            catch (const std::invalid_argument&) { argument_error = true; }
            Check(argument_error, "invalid forwarding argument count accepted");
            bool lease_blocks_retirement = false;
            try { registry.Unregister(player_id); }
            catch (const std::logic_error&) { lease_blocks_retirement = true; }
            Check(lease_blocks_retirement, "live property owner did not pin actor lifetime");
        }
        Check(registry.BorrowCount(player_id) == 0u && registry.BorrowCount(monster_id) == 0u,
              "property nodes or actor leases were not retired");
        registry.Unregister(player_id);
        registry.Unregister(monster_id);
        std::cout << "M01 Combat property chain and real model attributes passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
