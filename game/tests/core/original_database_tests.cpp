#include "core/resources/gameplay_database.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
using namespace pal4::portable;
void Check(bool value){if(!value)throw std::runtime_error("original database test failed");}
void Word(std::string& out,unsigned n){for(unsigned i=0;i<4;++i)out+=char(n>>(8*i));}
void Text(std::string& out,std::string_view text){Word(out,static_cast<unsigned>(text.size()));out+=text;}
void Table(std::string& out,std::string_view name,bool property){
    Text(out,name);Word(out,20060225);Text(out,name);Text(out,"");Word(out,0);Word(out,property?11:2);Word(out,1);
    auto field=[&](std::string_view n,unsigned type){Text(out,n);Word(out,type);Text(out,"");Text(out,"");};
    field("ID",1);if(property)field("TYPE",1);field(property?"PA_NAME":"STRING",2);
    if(property)for(const auto* name:{"PA_TEXTURE","PA_DESCRIPTION","PA_ATTACHED_EFFECT","PA_MODEL","PA_PROPERTY","PA_ICON"})field(name,2);
    if(property){field("PA_ATTACHED_SKILL",1);field("TARGET",1);}
    Word(out,20060223);Word(out,7);if(property)Word(out,4);Text(out,"test");
    if(property)for(const auto* value:{"texture","\xd0\xc2\xca\xd6","effect","model","<dc0>property</dc0>","icon"})Text(out,value);
    if(property){Word(out,381);Word(out,3);}
    Word(out,20060224);Word(out,20060226);
}
void PictureTable(std::string& out){
    Text(out,"PreviewInfo");Word(out,20060225);Text(out,"PreviewInfo");Text(out,"");Word(out,0);Word(out,4);Word(out,2);
    for(const auto& field:std::vector<std::pair<std::string,unsigned>>{{"FILE",2},{"ID",1},{"DESC",2},{"PREVIEW",2}}){Text(out,field.first);Word(out,field.second);Text(out,"");Text(out,"");}
    Word(out,20060223);Text(out,"Pal4A.bik");Word(out,0);Text(out,"movie");Text(out,"10");Word(out,20060224);
    Word(out,20060223);Text(out,"01.png");Word(out,100);Text(out,"picture");Text(out,"01");Word(out,20060224);Word(out,20060226);
}
void CombatTable(std::string& out){
    Text(out,"CombatScene");Word(out,20060225);Text(out,"CombatScene");Text(out,"");Word(out,0);Word(out,4);Word(out,3);
    auto field=[&](std::string_view name,unsigned type){Text(out,name);Word(out,type);Text(out,"");Text(out,"");};
    field("FLOOR",1);field("COMBAT_SCENE",2);field("ID",1);field("WORLD",2);
    auto row=[&](unsigned floor,std::string_view area,unsigned id){Word(out,20060223);Word(out,floor);Text(out,area);Word(out,id);Text(out,"M01");Word(out,20060224);};
    row(10,"old",1);row(10,"second",2);row(10,"replacement",1);Word(out,20060226);
}
void IntroductionTable(std::string& out){
    Text(out,"Introduction");Word(out,20060225);Text(out,"Introduction");Text(out,"");Word(out,0);Word(out,3);Word(out,1);
    auto field=[&](std::string_view name,unsigned type){Text(out,name);Word(out,type);Text(out,"");Text(out,"");};
    field("ID",1);field("NAME",2);field("INTRODUCTION",2);
    Word(out,20060223);Word(out,1);Text(out,"Name");Text(out,"Body");Word(out,20060224);Word(out,20060226);
}
void QuizTable(std::string& out){
    Text(out,"GameQuestion");Word(out,20060225);Text(out,"GameQuestion");Text(out,"");Word(out,0);Word(out,7);Word(out,1);
    auto field=[&](std::string_view name,unsigned type){Text(out,name);Word(out,type);Text(out,"");Text(out,"");};
    field("WINDOW",1);field("ANSWER_2",2);field("ID",1);field("QUESTION",2);field("RIGHT_ANSWER",1);field("ANSWER_1",2);field("ANSWER_3",2);
    Word(out,20060223);Word(out,2);Text(out,"B");Word(out,19);Text(out,"Question");Word(out,3);Text(out,"A");Text(out,"C");Word(out,20060224);Word(out,20060226);
}
void HelpTable(std::string& out){
    Text(out,"HelpTips");Word(out,20060225);Text(out,"HelpTips");Text(out,"");Word(out,0);Word(out,5);Word(out,2);
    auto field=[&](std::string_view name,unsigned type){Text(out,name);Word(out,type);Text(out,"");Text(out,"");};
    // Reordered schema proves name/type binding rather than x86 struct offsets.
    field("TIPS",2);field("QUEST_ID",1);field("WINDOW",1);field("ID",1);field("CLASS",2);
    for(unsigned id:{255u,256u}){
        Word(out,20060223);Text(out,"<dc0>Help\nBody</dc0>");Word(out,0xffffffff);Word(out,7);Word(out,id);Text(out,"\xd0\xc2\xca\xd6");Word(out,20060224);
    }
    Word(out,20060226);
}
void SaveStoryTable(std::string& out){
    Text(out,"StoryDesc");Word(out,20060225);Text(out,"StoryDesc");Text(out,"");Word(out,0);Word(out,3);Word(out,2);
    for(const auto& field:std::vector<std::pair<std::string,unsigned>>{{"ID",1},{"CHAPTER",2},{"DESCRIPTION",2}}){Text(out,field.first);Word(out,field.second);Text(out,"");Text(out,"");}
    // Preserve enumeration order, including signed thresholds and CP936 decode.
    for(unsigned threshold:{100u,0xffffffffu}){Word(out,20060223);Word(out,threshold);Text(out,"\xd0\xc2\xca\xd6");Text(out,"Story body");Word(out,20060224);}
    Word(out,20060226);
}
void JournalTables(std::string& out){
    Text(out,"Mission");Word(out,20060225);Text(out,"Mission");Text(out,"");Word(out,0);Word(out,8);Word(out,1);
    auto field=[&](std::string_view name,unsigned type){Text(out,name);Word(out,type);Text(out,"");Text(out,"");};
    // Reordered columns prove names/types rather than original x86 offsets.
    field("DESCRIPTION",2);field("STORY_PER",3);field("TRUNK",1);field("NAME",2);
    field("STORY_SHOW",1);field("DEPENDED_ID",1);field("PICTURE",2);field("QUEST_ID",1);
    Word(out,20060223);Text(out,"<dc0>Body\nText</dc0>");Word(out,0x3f000000);Word(out,2);Text(out,"\xd0\xc2\xca\xd6");
    Word(out,0xffffffff);Word(out,77);Text(out,"q01");Word(out,21);Word(out,20060224);Word(out,20060226);
    Text(out,"Story");Word(out,20060225);Text(out,"Story");Text(out,"");Word(out,0);Word(out,3);Word(out,2);
    field("MEMO",2);field("ID",1);field("NAME",2);
    for(unsigned id:{100u,200u}){Word(out,20060223);Text(out,"<dc0>Story</dc0>");Word(out,id);Text(out,"Chapter");Word(out,20060224);}Word(out,20060226);
    SaveStoryTable(out);
}
int main(int argc,char** argv){try{
    if(argc==2){const auto db=ReadOriginalDatabasePackage(argv[1]);
        Check(!db.save_story_records.empty());
        Check(db.property_table.rows.size()==db.properties.size());
        // Real CPK records: 龙胆草 restores party HP; 鼠儿果 restores one MP.
        const auto& gentian=db.properties.at(3004u);const auto& mousefruit=db.properties.at(3006u);
        Check(gentian.name=="龙胆草" && gentian.category==0u && gentian.target_type==3u && gentian.attached_skill==7204u);
        Check(mousefruit.name=="鼠儿果" && mousefruit.category==0u && mousefruit.target_type==1u && mousefruit.attached_skill==7206u);
        Check(std::any_of(db.property_table.fields.begin(),db.property_table.fields.end(),[](const auto& field){return field.name=="PRIZE_LEVEL" && field.type==1u;}));
        Check(db.help_topics.size()==11 && db.help_tips.size()==85);
        Check(db.help_topics.front().id==0 && db.help_topics.front().title=="新手上路");
        Check(db.help_tips.front().id==1 && db.help_tips.front().title=="储存游戏进度" && db.help_tips.front().text.find("<image set=maimai0 name=sy_xitong/>")!=std::string::npos);
        auto hash=[](std::string_view text){std::uint64_t value=14695981039346656037ull;for(unsigned char byte:text){value^=byte;value*=1099511628211ull;}return value;};
        for(const auto& topic:db.help_topics)std::cout<<"HELP_TOPIC "<<topic.id<<' '<<hash(topic.title)<<'\n';
        for(const auto& tip:db.help_tips)std::cout<<"HELP_TIP "<<tip.id<<' '<<tip.topic_id<<' '<<tip.unlock_progress<<' '<<hash(tip.title)<<' '<<hash(tip.text)<<'\n';
        Check(db.combat_areas.size()==58);Check(ResolveCombatArea(db.combat_areas,"m01",25,0)=="M01");Check(db.introductions.size()==18);Check(db.introductions.front().id==1 && db.introductions.front().name=="仙剑足迹" && !db.introductions.front().text.empty());std::cout<<"original combat areas="<<db.combat_areas.size()<<" introductions="<<db.introductions.size()<<'\n';return 0;}
    if(argc==5){const auto db=ReadOriginalDatabasePackage(argv[1]);std::ifstream in(argv[2],std::ios::binary);const auto expected=ReadPropertyCatalog(in);Check(db.properties.size()==expected.size());for(const auto& [id,p]:expected){const auto& actual=db.properties.at(id);Check(p.category==actual.category && p.name==actual.name);}
        std::ifstream tutorials(argv[3],std::ios::binary);const auto tutorial=ReadTextCatalog(tutorials,"P4TU");Check(db.tutorials==tutorial);
        std::ifstream strings(argv[4],std::ios::binary);const auto text=ReadTextCatalog(strings,"P4GS");for(const auto& [id,value]:text)Check(db.game_strings.at(id)==value);
        std::cout<<"original package properties="<<db.properties.size()<<" tutorials="<<db.tutorials.size()<<" strings="<<db.game_strings.size()<<'\n';return 0;}
    std::string data;Text(data,"GAME_DB_FLAG");Word(data,20060228);Word(data,1);
    Text(data,"UI");Word(data,20060303);Text(data,"UI");Word(data,2);
    Word(data,7);Text(data,"\xd0\xc2\xca\xd6");Word(data,0);Text(data,"second");Word(data,20060304);
    Word(data,11);PictureTable(data);QuizTable(data);Table(data,"Property",true);Table(data,"Tutorial",false);Table(data,"GameString",false);CombatTable(data);IntroductionTable(data);HelpTable(data);JournalTables(data);
    auto parse=[](const std::string& s){return ReadOriginalDatabase(std::span(reinterpret_cast<const std::uint8_t*>(s.data()),s.size()));};
    const auto db=parse(data);
    auto gameplay=[](const std::string& s){
        return ReadGameplayDatabase(std::span(reinterpret_cast<const std::uint8_t*>(s.data()),s.size()));
    };
    auto rejectsRecord=[](auto read,const std::string& input,std::string_view diagnostic){
        try{(void)read(input);}
        catch(const DatabaseRecordError& error){
            return std::string_view(error.what()).find(diagnostic)!=std::string_view::npos;
        }
        return false;
    };
    auto blank_cast=data;blank_cast.at(data.find("Name"))='\0';
    Check(rejectsRecord(parse,blank_cast,"table=Introduction row=1 id=1 field=NAME"));
    const auto playable=gameplay(blank_cast);
    Check(playable.introductions.empty() && playable.properties.contains(7) && playable.help_tips.size()==2);
    auto blank_item=data;blank_item.at(data.find("test",data.find("PA_NAME")))='\0';
    Check(rejectsRecord(parse,blank_item,"table=Property row=1 id=7 field=PA_NAME"));
    Check(rejectsRecord(gameplay,blank_item,"table=Property row=1 id=7 field=PA_NAME"));
    std::string property_row;Word(property_row,20060223);Word(property_row,7);Word(property_row,4);Text(property_row,"test");
    const auto row=data.find(property_row,data.find("PA_NAME"));Check(row!=data.npos);
    auto zero_id=data;zero_id.at(row+4)='\0';
    auto invalid_type=data;invalid_type.at(row+8)=5;
    Check(rejectsRecord(parse,zero_id,"table=Property row=1 id=0 field=ID"));
    Check(rejectsRecord(gameplay,zero_id,"table=Property row=1 id=0 field=ID"));
    Check(rejectsRecord(parse,invalid_type,"table=Property row=1 id=7 field=TYPE"));
    Check(rejectsRecord(gameplay,invalid_type,"table=Property row=1 id=7 field=TYPE"));
    auto bad_marker=data;bad_marker.at(data.find("Body",data.find("Introduction"))+4)^=1;
    bool framing_rejected=false;
    try{(void)gameplay(bad_marker);}catch(const std::runtime_error&){framing_rejected=true;}
    Check(framing_rejected);
    Check(db.quiz_questions.size()==1 && db.quiz_questions[0].id==19 && db.quiz_questions[0].category==2 && db.quiz_questions[0].right_answer==3 && db.quiz_questions[0].text[1]=="A" && db.quiz_questions[0].text[2]=="B");
    Check(db.missions.size()==1&&db.story_descriptions.size()==2);
    const auto& mission=db.missions.front();Check(mission.id==77&&mission.required==21&&mission.category==2&&mission.availability==-1&&mission.progress==.5f&&mission.title=="新手"&&mission.picture=="q01"&&mission.description=="<dc0>Body\nText</dc0>");
    Check(db.story_descriptions[0].id==100&&db.story_descriptions[1].id==200&&db.story_descriptions[1].description=="<dc0>Story</dc0>");
    Check(db.save_story_records.size()==2 && db.save_story_records[0].threshold==100 && db.save_story_records[0].first_text=="新手");
    auto wrong_mission=data;wrong_mission.replace(wrong_mission.find("DEPENDED_ID"),11,"BROKEN___ID");
    bool mission_rejected=false;try{(void)parse(wrong_mission);}catch(const std::runtime_error&){mission_rejected=true;}Check(mission_rejected);
    Check(db.property_table.rows.size()==1u && db.property_table.fields[0].name=="ID" && std::get<std::uint32_t>(db.property_table.rows[0][0])==7u);
    std::string save_data;Text(save_data,"GAME_DB_FLAG");Word(save_data,20060228);Word(save_data,0);Word(save_data,4);Table(save_data,"Property",true);Table(save_data,"Tutorial",false);Table(save_data,"GameString",false);SaveStoryTable(save_data);
    const auto save_db=parse(save_data);
    Check(save_db.save_story_records.size()==2 && save_db.save_story_records[0].threshold==100 && save_db.save_story_records[1].threshold==-1 && save_db.save_story_records[0].first_text=="新手" && save_db.save_story_records[1].second_text=="Story body");
    Check(save_db.story_descriptions.empty());
    Check(db.pictures.size()==2 && db.pictures[0].id==0 && db.pictures[0].file=="Pal4A.bik" && db.pictures[1].id==100 && db.pictures[1].preview=="01" && db.pictures[1].description=="picture");
    const auto& property=db.properties.at(7);
    Check(property.description=="新手" && property.property=="<dc0>property</dc0>" && property.model=="model" && property.texture=="texture" && property.icon=="icon" && property.attached_effect=="effect");
    Check(property.target_type==3u && property.attached_skill==381u);
    auto wrong_property=data;wrong_property.replace(wrong_property.find("PA_DESCRIPTION"),14,"PB_DESCRIPTION");
    bool property_rejected=false;try{(void)parse(wrong_property);}catch(const std::runtime_error&){property_rejected=true;}Check(property_rejected);
    Check(db.properties.at(7).category==4 && db.tutorials.at(7)=="test" && db.game_strings.at(7)=="test");Check(db.introductions.size()==1 && db.introductions[0].id==1 && db.introductions[0].name=="Name" && db.introductions[0].text=="Body");
    Check(db.combat_areas.size()==2 && ResolveCombatArea(db.combat_areas,"m01",25,0)=="replacement");
    Check(db.help_topics.size()==2 && db.help_topics[0].id==7 && db.help_topics[0].title=="新手" && db.help_topics[1].id==0);
    Check(db.help_tips.size()==2 && db.help_tips[0].id==255 && db.help_tips[1].id==256);
    Check(db.help_tips[0].topic_id==7 && db.help_tips[0].title=="新手" && db.help_tips[0].unlock_progress==-1 && db.help_tips[0].text=="<dc0>Help\nBody</dc0>");
    auto wrong_schema=data;wrong_schema.replace(wrong_schema.find("QUEST_ID"),8,"BROKENID");
    bool schema_rejected=false;try{(void)parse(wrong_schema);}catch(const std::runtime_error&){schema_rejected=true;}Check(schema_rejected);
    const std::vector<OriginalCombatArea> areas{{1,10,"M01","adjacent"},{2,0,"M01","fallback"},{3,10,"M01","later"}};
    Check(ResolveCombatArea(areas,"m01",25,0)=="adjacent");
    Check(ResolveCombatArea(areas,"M01",200,0)=="fallback");
    Check(ResolveCombatArea(areas,"other",25,0).empty());
    for(std::size_t n=0;n<data.size();++n){bool failed=false;try{(void)parse(data.substr(0,n));}catch(const std::exception&){failed=true;}Check(failed);}
    bool failed=false;try{(void)parse(data+"x");}catch(const std::exception&){failed=true;}Check(failed);
    std::cout<<"original database contracts passed\n";
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
