#include "core/combat/combat_player_equipment.h"
#include "core/characters/actor_renderer.h"
#include "core/characters/actor_dff_source.h"
#include "core/combat/combat_weapon_hef.h"
#include "core/effects/effect_particle.h"
#include "core/effects/particle_draw.h"
#include "core/effects/effect_renderer.h"
#include "core/combat/combat_model_binding.h"
#include "core/combat/combat_model_lifecycle.h"
#include "core/combat/combat_player_model.h"
#include "core/effects/render_backend.h"
#include "core/characters/actor_manager_player_equipment_attachments.h"
#include "core/characters/player_manager_slot_equipment.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>

namespace pal4::portable {
namespace {
using Selection=pal4::ActorManagerPlayerEquipmentAttachments;
struct EquipmentText {std::uint32_t offset;std::string_view field;};
constexpr std::array fields{
    EquipmentText{204,"EA_EF1"},EquipmentText{220,"EA_MODEL"},EquipmentText{236,"EA_TEXTURE"},
    EquipmentText{252,"EA_EF2"},EquipmentText{284,"EA_LHAND"},EquipmentText{300,"EA_RHAND"},EquipmentText{316,"EA_EF3"}};
class Runtime final:public pal4::IActorManagerPlayerEquipmentRuntime {
    static constexpr std::uint32_t actor=0x1000,body=0x2000,inventory=0x3000,record=0x4000,texts=0x100000;
    CombatPlayerModel& player_;ICombatSceneModel& model_;ICombatPlayerHandModels& hands_;
    std::int32_t story_;const EquipmentInstance* selected_{};
    std::string_view Field(const EquipmentText& spec) const {
        if(!selected_)throw std::logic_error("Combat equipment record is not selected");
        const RoleField* found{};
        for(const auto& field:selected_->snapshot.fields)if(field.name==spec.field){
            if(found)throw std::logic_error("duplicate Combat equipment text field");
            found=&field;
        }
        if(!found || found->type!=2 || !std::holds_alternative<std::string>(found->value))
            throw std::logic_error("Combat equipment text field missing or invalid");
        return std::get<std::string>(found->value);
    }
    std::string_view Text(std::uint32_t value) const {
        switch(value){
        case Selection::kEmptyText:case Selection::kEmptyError:return {};
        case Selection::kJqja:return "JQJA";case Selection::kJqj1:return "JQJ1";
        case Selection::kJq02a:return "JQ02A";case Selection::kJq02:return "JQ02";
        case Selection::kWta:return "WTA";case Selection::kWl01:return "WL01";case Selection::kWm01:return "WM01";
        }
        for(const auto& spec:fields)if(value==texts+spec.offset)return Field(spec);
        throw std::out_of_range("Combat equipment text handle");
    }
    std::uint32_t Load(bool right,std::uint32_t receiver,const pal4::ActorManagerAttachmentRequest& request){
        if(receiver!=body || request.active!=1)throw std::logic_error("Combat equipment hand receiver or active flag");
        CombatHandLoadRequest decoded;decoded.right=right;decoded.hook=right?"hook_RHWeapon":"hook_LHWeapon";
        decoded.role_slot=request.slot;
        for(std::size_t i=0;i<decoded.text.size();++i)decoded.text[i]=Text(request.text[i]);
        return hands_.Load(player_,model_,decoded);
    }
public:
    Runtime(CombatPlayerModel& p,ICombatSceneModel& model,ICombatPlayerHandModels& h,std::int32_t story)
        :player_(p),model_(model),hands_(h),story_(story){}
    std::uint32_t ReadWord(std::uint32_t address) override{
        if(address==actor+896)return player_.Equipment()[0];
        if(address==actor+1192)return player_.RoleData().words[4];
        if(address==Selection::kVersion)return static_cast<std::uint32_t>(story_);
        for(const auto& spec:fields){
            if(address==record+spec.offset)return Field(spec).empty()?0:texts+spec.offset;
            if(address==record+spec.offset+4 && (spec.offset==284 || spec.offset==300)){
                const auto text=Field(spec);
                if(text.size()>std::numeric_limits<std::uint32_t>::max())throw std::overflow_error("Combat equipment text length");
                return static_cast<std::uint32_t>(text.size());
            }
        }
        throw std::out_of_range("Combat equipment scalar field");
    }
    std::uint32_t InventorySubsystem() override{return inventory;}
    std::uint32_t FindEquipment(std::uint32_t collection,std::uint32_t sequence,std::uint32_t type) override{
        if(collection!=inventory+124 || type!=7)throw std::logic_error("Combat equipment inventory selection");
        selected_=nullptr;
        for(const auto& instance:player_.EquipmentInstances())if(instance.sequence==sequence){
            if(selected_)throw std::logic_error("duplicate Combat equipment instance sequence");
            selected_=&instance;
        }
        return selected_?record:0;
    }
    bool TextDiffers(std::uint32_t first,std::uint32_t second) override{
        if(first!=body+496 || second!=actor+1144)throw std::logic_error("Combat equipment body comparison");
        return model_.View().playback.ModelName()!=player_.RequestedModel();
    }
    std::uint32_t LoadLeft(std::uint32_t receiver,const pal4::ActorManagerAttachmentRequest& request) override{return Load(false,receiver,request);}
    std::uint32_t LoadRight(std::uint32_t receiver,const pal4::ActorManagerAttachmentRequest& request) override{return Load(true,receiver,request);}
    void Refresh(){(void)Selection::Refresh(actor,body,*this);}
};
}
CombatPlayerEquipment::CombatPlayerEquipment(ICombatPlayerHandModels& hands,std::function<std::int32_t()> story)
    :hands_(hands),story_(std::move(story)){
    if(!story_)throw std::invalid_argument("Combat equipment requires the current story");
}
void CombatPlayerEquipment::RefreshEquipment(CombatPlayerModel& player,ICombatSceneModel& model){
    if(busy_)throw std::logic_error("Combat Player equipment refresh reentered");
    struct Guard{bool& value;~Guard(){value=false;}} guard{busy_};busy_=true;
    Runtime runtime(player,model,hands_,story_());runtime.Refresh();
}

namespace {
const BinaryXmlNode* HefConfig(const BinaryXmlNode& node) {
    if(node.FindAttribute("Hook_Tag") || node.FindAttribute("Attr_Prt_Texture"))return &node;
    for(const auto& child:node.children)
        if(const auto* config=HefConfig(child))return config;
    return nullptr;
}

class CombatHandAttachments final:public ICombatChildResources {
    struct Entry final {
        CombatHandLoadRequest request;
        Actor actor;
        std::unique_ptr<ActorRenderer> renderer;
        std::unique_ptr<ActorHandAttachment> binding;
        struct Hef {
            std::optional<BinaryXmlNode> config;
            std::unique_ptr<CombatWeaponHef> strip;
            std::unique_ptr<EffectParticle> particles;
            std::unique_ptr<EffectRenderer> renderer;
            Scene particle_mesh;
        };
        std::array<Hef,2> hef;
    };
    RenderBackend& backend_;
    std::shared_ptr<ArenaSource> source_;
    std::shared_ptr<int> lifetime_;
    std::shared_ptr<int> owner_;
    EffectTextures* textures_{};CombatPlayerHandModels::HefReader hef_read_;
    ParticleRandom* random_{};
    ParticleCounts counts_;
    std::vector<Entry> entries_;
    std::uint32_t next_{1};
    std::array<bool,2> active_{true,true};
    bool closed_{};
public:
    CombatHandAttachments(RenderBackend& backend,std::shared_ptr<ArenaSource> source,std::shared_ptr<int> lifetime,
        std::shared_ptr<int> owner,EffectTextures* textures,CombatPlayerHandModels::HefReader read,ParticleRandom* random)
        :backend_(backend),source_(std::move(source)),lifetime_(std::move(lifetime)),owner_(std::move(owner)),
         textures_(textures),hef_read_(std::move(read)),random_(random) {}
    void StopHef(Entry& entry){
        for(auto& slot:entry.hef){
            if(slot.strip)slot.strip->Close();
            slot.strip.reset();slot.particles.reset();slot.renderer.reset();slot.particle_mesh={};
        }
    }
    static Matrix EmitterWorld(const Entry& entry){
        const auto matrix=entry.renderer->NamedHookWorldMatrix("hook_effect");
        if(!matrix)throw std::logic_error("weapon HEF particle emitter frame missing");
        return *matrix;
    }
    void StartHef(Entry& entry){
        for(auto& slot:entry.hef)if(slot.config){
            const auto* tag=slot.config->FindAttribute("Hook_Tag");
            const auto type=tag?tag->ToInt(0):0u;
            if(type==1u){
                const bool c=entry.renderer->NamedHookWorldMatrix("hook_blade_c").has_value();
                const bool d=entry.renderer->NamedHookWorldMatrix("hook_blade_d").has_value();
                if(c!=d)throw std::logic_error("weapon HEF secondary hooks are incomplete");
                if(!entry.renderer->NamedHookWorldMatrix("hook_blade_a") || !entry.renderer->NamedHookWorldMatrix("hook_blade_b"))
                    throw std::logic_error("weapon HEF primary hooks are missing");
                slot.strip=std::make_unique<CombatWeaponHef>(*slot.config,*textures_,c);
            }else if(type==0u){
                if(!random_)throw std::logic_error("weapon HEF particle CRT random owner missing");
                const auto atomic=FindActorHookAtomic(entry.actor,"hook_effect");
                if(!atomic || !entry.actor.render_bindings || !entry.actor.bind_vertices || !entry.actor.dff_source)
                    throw std::logic_error("weapon HEF original particle emitter geometry is missing");
                const auto geometry=entry.actor.render_bindings->atomics.at(*atomic).geometry;
                if(geometry>=entry.actor.dff_source->geometry_skinned.size())
                    throw std::logic_error("weapon HEF original particle emitter skin metadata is missing");
                if(entry.actor.dff_source->geometry_skinned[geometry])
                    throw std::logic_error("weapon HEF skinned particle emitter is not bound");
                const auto& vertices=entry.actor.bind_vertices->at(geometry);
                slot.particles=std::make_unique<EffectParticle>(*slot.config,*textures_,*random_,counts_,vertices,EmitterWorld(entry));
                slot.particle_mesh=CreateParticleDrawMesh(*slot.particles);
            }else throw std::logic_error("unsupported weapon HEF Hook_Tag");
            slot.renderer=backend_.createEffect();if(!slot.renderer)throw std::logic_error("weapon HEF renderer unavailable");
            slot.renderer->Build(slot.strip?slot.strip->Mesh().textures:slot.particle_mesh.textures);
        }
    }
    static CombatWeaponHef::Point Hook(ActorRenderer& renderer,std::string_view name){const auto matrix=renderer.NamedHookWorldMatrix(name);if(!matrix)throw std::logic_error("live weapon HEF hook disappeared");return {(*matrix)[12],(*matrix)[13],(*matrix)[14]};}

    bool Uses(RenderBackend& backend,const std::shared_ptr<ArenaSource>& source,const std::shared_ptr<int>& owner)const noexcept{
        return &backend_==&backend && source_==source && owner_==owner;
    }

    std::uint32_t Add(ActorRenderer& body,const CombatHandLoadRequest& request) {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        if(!backend_.device().resourceChangesAllowed())
            throw std::logic_error("Combat hand GPU resource creation requires an idle current device");
        if(request.text[0].empty() || request.hook.empty() || request.role_slot>3u)
            throw std::invalid_argument("Combat hand request is incomplete");
        if(request.hook!=(request.right?"hook_RHWeapon":"hook_LHWeapon"))
            throw std::invalid_argument("Combat hand request has the wrong side hook");
        if(!request.text[4].empty())throw std::logic_error("Combat hand ordinary EFT owner is not bound");
        if((!request.text[2].empty() || !request.text[3].empty()) && (!textures_ || !hef_read_))
            throw std::logic_error("Combat hand XML effect owner is not bound");
        if(!next_)throw std::overflow_error("Combat hand resource token space exhausted");

        const std::string package=request.alternate_resource?"PALWeapon":"PALObject";
        const std::string directory="gamedata\\"+package+"\\"+request.text[0]+"\\";
        auto actor=source_->ReadOriginalActorResource(
            directory,request.text[0],request.text[1],true);
        PrepareActorInstanceRoot(actor);
        auto renderer=backend_.createActor();
        if(!renderer)throw std::runtime_error("RenderBackend did not create a Combat hand renderer");
        renderer->Build(actor);
        // The original loader selects the package and the attachment rotation
        // separately. Combat passes the role slot as the animation id.
        auto binding=body.AttachCombatHand(*renderer,request.hook,request.role_slot);
        if(!binding)throw std::logic_error("Combat hand binding owner unavailable");
        Entry entry{request,std::move(actor),std::move(renderer),std::move(binding),{}};
        try{
            for(unsigned i=0;i<2;++i)if(!request.text[2+i].empty()){
                const auto name=request.text[2+i];
                if(name.find_first_of("/\\")!=std::string::npos || name=="." || name=="..")throw std::invalid_argument("invalid weapon HEF name");
                auto bytes=hef_read_("script\\"+name+".hef");if(!bytes)throw std::runtime_error("original weapon HEF missing: "+name);
                BinaryXmlConfig xml;
                if(!xml.Parse(*bytes))throw std::runtime_error("invalid original weapon HEF: "+name);
                const auto* config=HefConfig(xml.Root());
                if(!config)throw std::runtime_error("original weapon HEF has no effect configuration: "+name);
                entry.hef[i].config=*config;
            }
            entry.binding->Synchronize();if(active_[request.right?1u:0u])StartHef(entry);
        }catch(...){StopHef(entry);entry.binding->Close();throw;}
        const auto token=next_++;entries_.push_back(std::move(entry));return token;
    }

    void RenderAttached(const CombatBoundModelView& body,
                        std::span<const Matrix> pose,SceneRenderQueue* queue) override {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        if(pose.size()!=ActorSkinFrameCount(body.actor))
            throw std::logic_error("Combat hand attachment pose frame count differs from its body");
        RenderHands(queue);
    }
    void RenderHands(SceneRenderQueue* queue) {
        for(bool right:{false,true}) for(auto& entry:entries_) {
            if(entry.request.right!=right || !active_[right?1u:0u])continue;
            entry.binding->Synchronize();
            ActorRenderOptions options;options.alpha_queue=queue;
            entry.renderer->Render({},options);
        }
    }

    void AdvanceAttached(float elapsed) override {
        for(auto& entry:entries_)if(active_[entry.request.right?1u:0u]){
            entry.binding->Synchronize();
            for(auto& slot:entry.hef){
                if(slot.particles){
                    slot.particles->SetParentTransform(EmitterWorld(entry));
                    if(slot.particles->IsCollection())
                        if(auto camera=backend_.device().observedCamera())slot.particles->SetSceneCamera(*camera);
                    slot.particles->Advance(elapsed);
                }
                if(!slot.strip)continue;
                const CombatWeaponHef::Pair primary{Hook(*entry.renderer,"hook_blade_a"),Hook(*entry.renderer,"hook_blade_b")};
                const auto c=entry.renderer->NamedHookWorldMatrix("hook_blade_c"),d=entry.renderer->NamedHookWorldMatrix("hook_blade_d");
                std::optional<CombatWeaponHef::Pair> secondary;
                if(c && d)secondary=CombatWeaponHef::Pair{{{(*c)[12],(*c)[13],(*c)[14]},{(*d)[12],(*d)[13],(*d)[14]}}};
                slot.strip->Advance(elapsed,primary,secondary);
            }
        }
    }
    void RenderAttachedEffects() override {
        constexpr Matrix identity{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1};
        for(auto& entry:entries_)if(active_[entry.request.right?1u:0u])for(auto& slot:entry.hef){
            if(slot.strip){
                const auto mesh=slot.strip->Mesh();
                if(!mesh.draws.empty())slot.renderer->Render(mesh.vertices,mesh.draws,identity,slot.strip->RenderState());
            }
            if(slot.particles){
                const auto camera=backend_.device().observedCamera();
                if(!camera)throw std::logic_error("weapon HEF particle scene camera missing");
                DrawAttachedParticles(*slot.renderer,slot.particle_mesh,*slot.particles,*camera);
            }
        }
    }
    bool HasHand(bool right) const override {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        return std::any_of(entries_.begin(),entries_.end(),[&](const auto& e){return e.request.right==right;});
    }
    std::vector<CombatHandObservation> ObserveHands() const override {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        std::vector<CombatHandObservation> result;result.reserve(entries_.size());
        for(const auto& entry:entries_){
            result.push_back({entry.request.right,active_[entry.request.right?1u:0u],
                entry.request.alternate_resource,entry.request.hook,entry.request.text[0],
                entry.request.text[1],entry.renderer->BorrowRootFrameState()});
        }
        return result;
    }
    void SetHandMaterialColor(bool right,std::uint32_t color) override {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        for(auto& entry:entries_)if(entry.request.right==right){
            entry.renderer->SetMaterialColor(color);
            ApplyCombatModelMaterial(entry.actor,color);
        }
    }
    void RefreshHandAlphaBindings(bool right) override {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        for(auto& entry:entries_)if(entry.request.right==right)entry.renderer->RefreshAlphaBindings();
    }

    void Deactivate() override {
        for(auto& entry:entries_){StopHef(entry);entry.binding->Close();}
        entries_.clear();
    }
    void SetHandActive(bool right,bool active) override {
        if(closed_)throw std::logic_error("Combat hand resource owner is closed");
        const auto side=right?1u:0u;if(active_[side]==active)return;
        for(auto& entry:entries_)if(entry.request.right==right){if(active)StartHef(entry);else StopHef(entry);}
        active_[side]=active;
    }
    void Close() override {
        for(auto& entry:entries_){StopHef(entry);entry.binding->Close();}
        entries_.clear();
        closed_=true;
    }
};

class SceneWeaponVisuals final:public ScenePlayerWeaponVisuals,public IPlayerManagerSlotEquipmentRuntime {
    static constexpr std::uint32_t player=0x1000,inventory=0x2000,record=0x3000,text=0x4000;
    CombatHandAttachments hands_;
    ActorRenderer& renderer_;
    const PlayerSlot& slot_;
    const EquipmentInstance* instance_{};
    std::string_view Field(std::uint32_t offset) const {
        for(const auto& spec:fields)if(spec.offset==offset){
            const auto& fields=instance_->snapshot.fields;
            const auto found=std::find_if(fields.begin(),fields.end(),[&](const auto& value){return value.name==spec.field;});
            if(found==fields.end() || found->type!=2u)throw std::logic_error("missing scene weapon text field");
            return std::get<std::string>(found->value);
        }
        throw std::logic_error("invalid scene weapon text offset");
    }
    std::string String(std::uint32_t handle) const {return handle?std::string(Field(handle-text)):std::string{};}
    void Load(bool right,const PlayerEquipmentVisuals& visual){
        auto model=String(visual.primary);
        if(model.empty())return;
        CombatHandLoadRequest request;
        request.right=right;
        request.hook=right?"hook_RHWeapon":"hook_LHWeapon";
        request.role_slot=slot_.combat_source.Role().words[4];
        request.text={std::move(model),String(visual.secondary),String(visual.extra),String(visual.trailing),{}};
        hands_.Add(renderer_,request);
    }
public:
    SceneWeaponVisuals(RenderBackend& backend,ActorRenderer& renderer,std::shared_ptr<ArenaSource> source,
        const PlayerSlot& slot,const EquipmentInstance& instance,EffectTextures* textures,CombatPlayerHandModels::HefReader reader,
        ParticleRandom* random)
        :hands_(backend,std::move(source),{},{},textures,std::move(reader),random),renderer_(renderer),slot_(slot),instance_(&instance){}
    ~SceneWeaponVisuals() override {hands_.Close();}
    void Apply(){(void)PlayerManagerSlotEquipment::Apply(player,*this);instance_=nullptr;}
    void Render(SceneRenderQueue& queue) override {hands_.RenderHands(&queue);hands_.RenderAttachedEffects();}
    void Advance(float seconds) override {hands_.AdvanceAttached(seconds);}
    std::uint32_t ReadDword(std::uint32_t address) override {
        if(address==player+4u)return 1u;
        if(address==player+0x920u)return slot_.equipment[0];
        if(address==record+0x120u)return static_cast<std::uint32_t>(Field(284u).size());
        if(address==record+0x130u)return static_cast<std::uint32_t>(Field(300u).size());
        const auto offset=address-record;
        return Field(offset).empty()?0u:text+offset;
    }
    std::uint32_t InventoryManager() override {return inventory;}
    std::uint32_t FindItem(std::uint32_t,std::uint32_t sequence,std::uint32_t) override {return sequence==instance_->sequence?record:0u;}
    std::uint32_t CreateName(std::uint32_t value) override {return value;}
    bool NameEquals(std::uint32_t,const char* expected) override {return slot_.name==expected;}
    std::uint32_t CleanupName(std::uint32_t) override {return 0;}
    std::uint32_t EmptyText() override {return 0;}
    std::uint32_t SharedEffect() override {return 1;}
    std::uint32_t IndexedText(std::uint32_t,std::uint32_t index) override {return ReadDword(record+156u+16u*index);}
    void ApplyVisuals(std::uint32_t,const PlayerEquipmentVisuals& visual) override {Load(false,visual);}
    void ApplyWeapon(std::uint32_t,const PlayerEquipmentVisuals& visual) override {Load(true,visual);}
};
}

std::unique_ptr<ScenePlayerWeaponVisuals> LoadScenePlayerWeaponVisuals(RenderBackend& backend,
    ActorRenderer& renderer,std::shared_ptr<ArenaSource> source,const PlayerSlot& slot,
    std::span<const EquipmentInstance> instances,EffectTextures* textures,CombatPlayerHandModels::HefReader reader,
    ParticleRandom* random){
    const auto instance=std::find_if(instances.begin(),instances.end(),[&](const auto& value){return value.sequence==slot.equipment[0];});
    if(instance==instances.end())return {};
    auto result=std::make_unique<SceneWeaponVisuals>(backend,renderer,std::move(source),slot,*instance,textures,std::move(reader),random);
    result->Apply();
    return result;
}

struct CombatPlayerHandModels::Impl final {
    RenderBackend& backend;
    std::shared_ptr<ArenaSource> source;
    EffectTextures* textures{};CombatPlayerHandModels::HefReader hef_read;
    ParticleRandom* random{};
    std::shared_ptr<int> identity=std::make_shared<int>(0);
    std::vector<std::weak_ptr<int>> resources;
    explicit Impl(RenderBackend& value):backend(value){}
};

CombatPlayerHandModels::CombatPlayerHandModels(RenderBackend& value):impl_(std::make_unique<Impl>(value)){}
CombatPlayerHandModels::CombatPlayerHandModels(
    RenderBackend& backend,std::shared_ptr<ArenaSource> source)
    :CombatPlayerHandModels(backend) {BindSource(std::move(source));}
CombatPlayerHandModels::~CombatPlayerHandModels()=default;
void CombatPlayerHandModels::BindHefServices(EffectTextures& textures,HefReader reader,ParticleRandom* random){
    if(!reader || impl_->textures || impl_->source)throw std::invalid_argument("Combat hand HEF services already bound or invalid");
    impl_->textures=&textures;impl_->hef_read=std::move(reader);impl_->random=random;
}
void CombatPlayerHandModels::BindSource(std::shared_ptr<ArenaSource> source){
    auto& p=*impl_;if(!source || p.source)throw std::invalid_argument("Combat hand source is absent or already bound");
    if(std::any_of(p.resources.begin(),p.resources.end(),[](const auto& resource){return !resource.expired();}))
        throw std::logic_error("Combat hand resources outlived their source binding");
    p.resources.clear();p.source=std::move(source);
}
void CombatPlayerHandModels::UnbindSource(){
    auto& p=*impl_;if(!p.source)throw std::logic_error("Combat hand source is not bound");
    if(std::any_of(p.resources.begin(),p.resources.end(),[](const auto& resource){return !resource.expired();}))
        throw std::logic_error("Combat hand resources still borrow their source");
    p.resources.clear();p.source.reset();
}
bool CombatPlayerHandModels::HasSource()const noexcept{return bool(impl_->source);}
std::uint32_t CombatPlayerHandModels::Load(CombatPlayerModel&,
    ICombatSceneModel& model,const CombatHandLoadRequest& request) {
    if(!impl_->source)throw std::logic_error("Combat hand models require the actual bound Combat source");
    auto* resource=dynamic_cast<CombatHandAttachments*>(model.Resources());
    if(!resource) {
        if(model.Resources())
            throw std::logic_error("Combat Player child already owns a different resource set");
        auto lifetime=std::make_shared<int>(0);
        auto owned=std::make_unique<CombatHandAttachments>(impl_->backend,impl_->source,lifetime,impl_->identity,
            impl_->textures,impl_->hef_read,impl_->random);
        resource=owned.get();
        impl_->resources.push_back(lifetime);
        model.AdoptResources(std::move(owned));
    }
    if(!resource->Uses(impl_->backend,impl_->source,impl_->identity))throw std::logic_error("Combat hand model uses a foreign source or backend");
    return resource->Add(model.Renderer(),request);
}
}
