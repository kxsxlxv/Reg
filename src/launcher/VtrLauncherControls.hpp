#pragma once
#include "launcher/LauncherConfig.hpp"
#include <imgui.h>
#include <algorithm>
#include <array>
namespace reg::launcher {
// Shared by the actual Network card and its software acceptance snapshot.
inline void drawVtrControls(Profile& profile,std::uint64_t& lastSession,
                            std::array<char,4096>& catalogPath) {
    bool enabled=profile.vtrSession!=0;
    if(ImGui::Checkbox("VTR",&enabled)){
        if(enabled)profile.vtrSession=std::max<std::uint64_t>(1,lastSession);
        else{lastSession=profile.vtrSession;profile.vtrSession=0;}
    }
    if(!enabled){
        ImGui::SameLine();ImGui::TextDisabled("CVM1 (baseline)");return;
    }
    ImGui::TextDisabled("Session ID");
    ImGui::SetNextItemWidth(-1);
    auto session=profile.vtrSession;
    if(ImGui::InputScalar("##vtr-session",ImGuiDataType_U64,&session,nullptr,nullptr,"%llu")){
        profile.vtrSession=std::max<std::uint64_t>(1,session);
        lastSession=profile.vtrSession;
    }
    ImGui::TextDisabled("Каталог VTR (.toml)");
    ImGui::SetNextItemWidth(-1);
    ImGui::InputText("##vtr-catalog",catalogPath.data(),catalogPath.size());
    if(ImGui::IsItemHovered())ImGui::SetTooltip("Один каталог с отправителем; относительный путь от папки Reg.");
}
} // namespace reg::launcher
