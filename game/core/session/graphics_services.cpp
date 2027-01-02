#include "ui/game/dialog_assets.h"
#include "ui/game/dialog.h"
#include "ui/game/minimap.h"
#include "core/scripting/tutorial.h"
#include "core/session/graphics_services.h"
#include "core/session/game_session.h"
#include "core/session/cg.h"
#include "core/session/reward_discovery.h"
#include "core/effects/effect_system_process.h"
#include <stdexcept>
namespace pal4::portable {
namespace {
ChapterGraphicsServices& RequireGraphics(ChapterHost& host){
    if(!host.Graphics())throw std::logic_error("chapter compatibility graphics are not bound");
    return *host.Graphics();
}
}
ChapterHost::ChapterHost():effect_system_registry(AcquireProcessEffectSystemRegistry()){}
ChapterHost::ChapterHost(GameplayCrtRandom::TimeSource clock):effect_system_registry(AcquireProcessEffectSystemRegistry()),crt_random(std::move(clock)){}
ChapterHost::~ChapterHost(){
    if(scene_cg)scene_cg->AbandonGraphics();
    player_gob_attachment.reset();
    // The player loop may already have caught the first failure. In that
    // case no exception is in flight, but StopGame did not close the scene.
    if(player_scene)player_scene->Abandon();
    player_scene.reset();
    monster_gameplay.reset();
    scene_uv.reset();if(graphics_)graphics_->Abandon();
    // A host may die on a load failure without StopGame. SoundServices is
    // declared after SceneObjects, so reverse member destruction is too late.
    scene_interaction.reset();free_movement.reset();scene_objects.reset();machine_services.reset();
}
void ChapterHost::BindGraphics(std::unique_ptr<ChapterGraphicsServices> graphics){
    if(!graphics || graphics_)throw std::logic_error("chapter graphics require one non-null creating owner");
    graphics_=std::move(graphics);
}
void UploadChapterWorldGraphics(ChapterHost& host,const Scene& scene){RequireGraphics(host).UploadWorld(scene);}
void UploadChapterPlayerGraphics(ChapterHost& host,const Scene& scene){RequireGraphics(host).UploadPlayer(scene);}
void ReleaseChapterPlayerGraphics(ChapterHost& host){if(host.Graphics())host.Graphics()->ReleasePlayer();}
void ReleaseChapterPlaybackGraphics(ChapterHost& host){if(host.Graphics())host.Graphics()->ReleasePlayback();}
void ReleaseChapterSequenceGraphics(ChapterHost& host){if(host.Graphics())host.Graphics()->ReleaseSequence();}
void ReleaseEnvironmentGraphics(ChapterHost& host){
    if(host.Graphics())host.Graphics()->ReleaseEnvironmentGraphics(host);
    else host.environment_draws=host.environment_triangles=host.sky_triangles=0;
}
void UploadEnvironmentGraphics(ChapterHost& host){
    if(host.Graphics()){host.Graphics()->UploadEnvironmentGraphics(host);return;}
    ReleaseEnvironmentGraphics(host);
    if(host.arena && !host.scene_renderer)(void)RequireGraphics(host);
}
void DrawEnvironmentGraphics(ChapterHost& host,const Matrix& projection,bool sky){
    if(host.Graphics()){host.Graphics()->DrawEnvironmentGraphics(host,projection,sky);return;}
    if(!host.arena){if(!sky)host.environment_draws=host.environment_triangles=host.sky_triangles=0;return;}
    RequireGraphics(host).DrawEnvironmentGraphics(host,projection,sky);
}
void ReleaseNpcGraphics(ChapterHost& host){
    if(host.Graphics())host.Graphics()->ReleaseNpcGraphics(host);
    else host.npc_draws=host.npc_triangles=0;
}
void UploadNpcGraphics(ChapterHost& host){
    if(host.Graphics()){host.Graphics()->UploadNpcGraphics(host);return;}
    ReleaseNpcGraphics(host);
    if(host.scene_npcs && !host.scene_renderer)(void)RequireGraphics(host);
}
void ReleaseObjectGraphics(ChapterHost& host){
    if(host.Graphics())host.Graphics()->ReleaseObjectGraphics(host);
    else host.object_draws=host.object_triangles=0;
}
void UploadObjectGraphics(ChapterHost& host){
    if(host.Graphics()){host.Graphics()->UploadObjectGraphics(host);return;}
    ReleaseObjectGraphics(host);
    if(host.scene_objects && !host.scene_renderer)(void)RequireGraphics(host);
}
}
