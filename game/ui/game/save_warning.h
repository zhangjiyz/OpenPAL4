#pragma once
#include "core/saves/save_validation.h"

namespace pal4::portable {
inline constexpr char kSaveInvalidTitle[] = "存档地点名异常，可能被修改或损坏。仍要读取吗？";
inline constexpr char kSaveUnreadable[] = "存档无法读取。请检查文件是否完整，或选择其他存档。";
inline constexpr char kSaveInvalidData[] = "读档失败。存档可能被修改、损坏或版本不兼容。请恢复备份或换档。";
inline constexpr char kDatabaseUnavailable[] = "无法读取游戏数据库，请检查游戏数据或模组。";
inline constexpr char kSaveOverwriteWarning[] = "该存档数据异常，覆盖后无法恢复。确定覆盖吗？";
inline constexpr const char* SaveIssueWarning(SaveIssue issue) noexcept {
    switch(issue) {
    case SaveIssue::level: return "角色等级超出1至99级。存档可能被修改或损坏，请恢复备份或换档。";
    case SaveIssue::identity: return "角色与队伍槽位不符。存档可能被修改或损坏，请恢复备份或换档。";
    case SaveIssue::model: return "角色模型名异常。存档可能被修改或损坏，请恢复备份或换档。";
    case SaveIssue::equipment: return "角色装备在物品栏中不存在。存档可能被修改或损坏，请恢复备份或换档。";
    case SaveIssue::attributes: return "角色属性异常。存档可能被修改或损坏，请恢复备份或换档。";
    }
    return kSaveInvalidData;
}
}
