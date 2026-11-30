// Offline snapshot of the exact ImGui VTR legend renderer used by Reg.
// Uses SDL's software surface renderer, so no RTSP/Jetson/Vulkan/GPU needed.
#include "vtr/VtrCatalog.hpp"
#include "vtr/VtrLegend.hpp"
#include "vtr/VtrSceneDraw.hpp"
#include "vtr/VtrPhoto.hpp"
#include "render/ImGuiTheme.hpp"
#include "launcher/VtrLauncherControls.hpp"
#include "vtr/VtrUdpInput.hpp"
#include "recorder/VtrJournal.hpp"
#include "platform/UdpSender.hpp"
#include "render/GtRangeDashboard.hpp"
#include <implot.h>

#include <SDL3/SDL.h>
#include <imgui.h>
#include <imgui_impl_sdlrenderer3.h>

#include <cstdio>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <string>

int main(int argc,char** argv) {
    try {
        if (argc != 3 && argc != 4) {
            std::fprintf(stderr,"usage: vtr_legend_snapshot config/vtr.toml output.bmp [primitives|raster|editor|raster-editor|composite|scene|live|gt|replay|launcher]\n");
            return 2;
        }
        auto catalog=reg::vtr::readCatalog(argv[1]);
        if (!SDL_Init(SDL_INIT_VIDEO)) {
            std::fprintf(stderr,"SDL_Init: %s\n",SDL_GetError());
            return 2;
        }
        constexpr int w=1100;
        const bool primitives=argc==4 && std::string(argv[3])=="primitives";
        const bool raster=argc==4 && std::string(argv[3])=="raster";
        const bool rasterEditor=argc==4 && std::string(argv[3])=="raster-editor";
        const bool composite=argc==4 && std::string(argv[3])=="composite";
        const bool sceneTest=argc==4 && std::string(argv[3])=="scene";
        const bool replay=argc==4 && std::string(argv[3])=="replay";
        const bool live=replay||(argc==4 && std::string(argv[3])=="live");
        const bool gt=argc==4 && std::string(argv[3])=="gt";
        const bool launcher=argc==4 && std::string(argv[3])=="launcher";
        const int h=launcher?410:gt?720:1560;
        const bool editor=(argc==4 && std::string(argv[3])=="editor")||rasterEditor||composite;
        if(composite) {
            // A readable mixed fixture, not 14 coincident illustrative boxes.
            for(auto& o:catalog.outputs) o.visible=o.id==1||o.id==10||o.id==11||o.id==12;
        }
        SDL_Surface* surface=SDL_CreateSurface(w,h,SDL_PIXELFORMAT_RGBA32);
        if(!surface) { std::fprintf(stderr,"SDL_CreateSurface: %s\n",SDL_GetError());return 2; }
        SDL_Renderer* renderer=SDL_CreateSoftwareRenderer(surface);
        if(!renderer) { std::fprintf(stderr,"SDL_CreateSoftwareRenderer: %s\n",SDL_GetError());return 2; }
        // Receive the exact same frame through the native socket input before
        // capturing the real live draw path on the offline backend.
        reg::vtr::Catalog liveCatalog;liveCatalog.hash=9;
        reg::vtr::FramePtr liveFrame;
        if(live){
            using namespace reg::vtr;
            Output b;b.id=1;b.geometry="bbox";b.zOrder=10;
            b.box.stroke.color={0,1,0};b.box.stroke.width=4;b.label.show=true;
            b.label.backgroundAlpha=1;
            Output mask;mask.id=2;mask.geometry="mask";mask.osd.stroke.color={1,0,0};mask.osd.alpha=.5F;
            liveCatalog.outputs={mask,b};
            const std::string archiveCatalog=R"toml(format=1
[output.box]
id=1
semantic="diagnostic"
geometry="bbox"
z_order=10
box={color="#00FF00",edges="solid",edge_width=4,adaptive=false}
label={show=true,background_alpha=1.0}
[output.mask]
id=2
semantic="diagnostic"
geometry="mask"
osd={color="#FF0000",alpha=0.5}
)toml";
            if(replay)liveCatalog=parseCatalog(archiveCatalog);
            Frame f;f.sessionId=9;
            f.scene={{9,1},liveCatalog.hash,1920,1080,{{1,SceneBox{{480,270},{1440,810},"VTR exact frame"}},
                {2,SceneRaster{1920,1080,std::vector<std::uint8_t>(1920*1080,255)}}}};
            UdpInput input("127.0.0.1",0,liveCatalog,9,500);
            reg::platform::UdpSender source("127.0.0.1",input.localPort());
            auto packets=wire::fragmentParts(f,liveCatalog);
            packets.core.insert(packets.core.end(),packets.raster.begin(),packets.raster.end());
            for(const auto& packet:packets.core){
                if(!source.trySend(packet))return 3;
                input.poll();
            }
            liveFrame=input.store().take(f.scene.key);
            if(!liveFrame)return 3;
            if(replay){
                const auto dir=std::filesystem::temp_directory_path()/("reg-vtr-replay-snapshot-"+std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
                try{
                    reg::recorder::VtrJournalWriter writer({dir},archiveCatalog);writer.write(*liveFrame);writer.close();
                    reg::recorder::VtrReplayIndex index;index.loadDirectory(dir);auto saved=index.find(f.scene.key);
                    if(!saved||wire::encode(*saved->frame,*saved->catalog)!=wire::encode(*liveFrame,liveCatalog))throw std::runtime_error("replay roundtrip");
                    liveFrame=saved->frame;liveCatalog=*saved->catalog;std::filesystem::remove_all(dir);
                }catch(...){std::filesystem::remove_all(dir);throw;}
            }
        }
        reg::telemetry::GtRangeHistory history;
        const auto gtAnchor=std::chrono::steady_clock::now();
        if(gt){
            using namespace reg::vtr;
            Catalog c;c.hash=10;
            Output a;a.id=1;a.key="channel_a";a.geometry="bbox";a.benchmark="bbox_iou";a.visible=false;
            a.box.stroke.color={1,.55F,.2F};Output b=a;b.id=2;b.key="channel_b";b.visible=true;
            b.box.stroke.color={.2F,1,.6F};b.box.stroke.pattern="dashed";
            c.outputs={a,b};
            for(unsigned i=0;i<80;++i){
                auto time=gtAnchor-std::chrono::milliseconds((79-i)*250);
                reg::media::GtMetadata g;g.status=reg::media::GtStatus::Ready;g.source.key={3,i+1};
                g.videoWidth=1920;g.videoHeight=1080;
                reg::media::GtObject o;o.id="GT-01";o.visible=true;o.validBox=true;o.validRange=true;
                o.xyxyVideo={500,300,700,450};o.rangeM=800-i*4.0;g.objects.push_back(o);
                history.observeGt(g,time);
                Frame f;f.sessionId=4;f.receivedAt=time;f.scene={g.source.key,c.hash,1920,1080,{}};
                if(i%4==0||i%4==1){f.scene.items.push_back({1,SceneBox{{500,300},{700,450},"A"}});
                    f.observations.push_back({0,1,0,IdScope::FrameLocal,Lifecycle::Unspecified,GeometryState::Observed,true,false,false,.8F});}
                if(i%4==0||i%4==2){auto index=static_cast<std::uint32_t>(f.scene.items.size());
                    f.scene.items.push_back({2,SceneBox{{500,300},{700,450},"B"}});
                    f.observations.push_back({index,2,0,IdScope::Persistent,Lifecycle::Confirmed,GeometryState::Observed,true,false,false,.9F});}
                history.observeVtr(f,c);
            }
            if(history.diagnostics().matchedTargets!=80||history.diagnostics().joinedFrames!=80)return 3;
        }
        const auto gtTracks=history.snapshot(gtAnchor);
        IMGUI_CHECKVERSION();
        ImGui::CreateContext();
        if(gt)ImPlot::CreateContext();
        reg::render::GtRangeDashboard dashboard;
        reg::render::GtRangeViewSettings gtView;
        gtView.windowSeconds=20.0;
        ImGuiIO& io=ImGui::GetIO();
        io.IniFilename=nullptr;
        io.DisplaySize={static_cast<float>(w),static_cast<float>(h)};
        io.DisplayFramebufferScale={1.0F,1.0F};
        io.DeltaTime=1.0F/60.0F;
        reg::render::configureRegImGuiTheme(1.0F);
        reg::vtr::installPreviewPhoto(ImGui::GetIO().Fonts);
        reg::vtr::PreviewPhoto photo;
        if (!reg::vtr::previewPhoto(photo)) {
            std::fprintf(stderr,"VTR authentic photo atlas missing\\n");
            return 3;
        }
        if(!ImGui_ImplSDLRenderer3_Init(renderer)) {
            std::fprintf(stderr,"ImGui software backend init failed\n");
            return 2;
        }
        // ImGui tab selection is deferred until a subsequent frame:
        // SetSelected in BeginTabItem() cannot reliably show content in
        // the first layout pass. Warm up tabs before capturing frame four.
        reg::launcher::Profile profileOn,profileOff;
        profileOn.vtrSession=18446744073709551614ULL;
        std::uint64_t lastOn=profileOn.vtrSession,lastOff=1;
        std::array<char,4096> catalogOn{},catalogOff{};
        std::snprintf(catalogOn.data(),catalogOn.size(),"%s","config/vtr.toml");
        std::snprintf(catalogOff.data(),catalogOff.size(),"%s","config/vtr.toml");
        bool legendVisible = false;
        auto visiblePage=reg::vtr::LegendPage::None;
        for (int frame = 0; frame < 4; ++frame) {
            ImGui_ImplSDLRenderer3_NewFrame();
            ImGui::NewFrame();
            if(launcher){
                ImGui::SetNextWindowPos({0,0},ImGuiCond_Always);
                ImGui::SetNextWindowSize({static_cast<float>(w),static_cast<float>(h)},ImGuiCond_Always);
                ImGui::Begin("Launcher VTR",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings);
                ImGui::TextUnformatted("Launcher / Сеть и удалённый UI");
                if(ImGui::BeginTable("network",2,ImGuiTableFlags_SizingStretchSame)){
                    for(int i=0;i<2;++i){
                        ImGui::TableNextColumn();ImGui::PushID(i);
                        auto& profile=i?profileOff:profileOn;
                        ImGui::PushStyleColor(ImGuiCol_ChildBg,ImVec4(.124f,.143f,.197f,1));
                        ImGui::BeginChild("network-card",{0,330},ImGuiChildFlags_Borders);
                        ImGui::TextColored({.52f,.69f,1,1},"Сеть и удалённый UI");
                        ImGui::TextDisabled("Порт UDP метаданных");
                        ImGui::SetNextItemWidth(-1);ImGui::InputInt("##port",&profile.metadataPort,0,0);
                        reg::launcher::drawVtrControls(profile,i?lastOff:lastOn,i?catalogOff:catalogOn);
                        ImGui::Checkbox("Приём NetImgui",&profile.netImguiEnabled);
                        ImGui::TextDisabled("Порт TCP NetImgui");
                        ImGui::SetNextItemWidth(-1);ImGui::InputInt("##netimgui",&profile.netImguiPort,0,0);
                        ImGui::EndChild();ImGui::PopStyleColor();ImGui::PopID();
                    }
                    ImGui::EndTable();
                }
                ImGui::End();legendVisible=true;
            }else if(live){
                auto* draw=ImGui::GetForegroundDrawList();
                const reg::video::VideoTransform transform(1920,1080,w,h);
                const auto v=transform.viewport();
                draw->AddRectFilled({v.x,v.y},{v.x+v.width,v.y+v.height},IM_COL32(18,22,30,255));
                if(!reg::vtr::draw::sceneVideo(draw,liveFrame->scene,liveCatalog,liveFrame->scene.key,transform))return 3;
                draw->AddText({20,20},IM_COL32_WHITE,replay?"Replay VTR draw path / VTRJ / 1920x1080":"Live VTR draw path / UDP / 1920x1080");
                draw->AddText({20,45},IM_COL32_WHITE,"Full-HD mask (bounded display sampling), letterbox, BBOX");
                legendVisible=true;
            }else if(gt){
                ImGui::SetNextWindowPos({0,0},ImGuiCond_Always);
                ImGui::SetNextWindowSize({static_cast<float>(w),static_cast<float>(h)},ImGuiCond_Always);
                ImGui::Begin("VTR GT",nullptr,ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings);
                ImGui::TextUnformatted("VTR / GT: two benchmark outputs");
                ImGui::TextColored({1,.55F,.2F,1},"#1 channel_a (OSD hidden)");
                ImGui::SameLine();ImGui::TextColored({.2F,1,.6F,1},"#2 channel_b");
                dashboard.draw(gtTracks,{},history.diagnostics(),gtAnchor,false,gtView);
                ImGui::End();legendVisible=true;
            }else if(sceneTest) {
                using namespace reg::vtr;
                Catalog c;c.hash=7;
                Output box;box.id=1;box.geometry="bbox";box.zOrder=10;
                box.box.stroke.pattern="none";box.box.fill={0,1,0};box.box.fillAlpha=1;
                Output mask;mask.id=2;mask.geometry="mask";mask.zOrder=0;
                mask.osd.stroke.color={1,0,0};mask.osd.alpha=0.5F;
                c.outputs={mask,box};
                Scene scene{{4,5},7,100,100,{{1,SceneBox{{25,25},{75,75},""}},
                    {2,SceneRaster{2,2,{255,0,128,255}}}}};
                auto* draw=ImGui::GetForegroundDrawList();
                draw->AddText({100,65},IM_COL32_WHITE,"Raster below vector");
                draw->AddText({400,65},IM_COL32_WHITE,"Raster above vector");
                draw->AddText({700,65},IM_COL32_WHITE,"Wrong FrameKey: empty");
                if(!reg::vtr::draw::sceneReference(draw,scene,c,scene.key,{100,100},{300,300})) return 3;
                c.outputs[0].zOrder=20;
                if(!reg::vtr::draw::sceneReference(draw,scene,c,scene.key,{400,100},{600,300})) return 3;
                if(reg::vtr::draw::sceneReference(draw,scene,c,{4,6},{700,100},{900,300})) return 3;
                legendVisible=true;
            } else if(raster) {
                // Exercise actual ImGui/SDL raster output, not just vertices.
                // Use exact integer/half-pixel centers for each width.
                auto* draw=ImGui::GetForegroundDrawList();
                for(int n=1;n<=4;++n) {
                    reg::vtr::Box box;
                    box.stroke.color={0,1,0};
                    box.stroke.width=static_cast<float>(n);
                    const float off=n%2?0.5F:0.0F;
                    const float x=30.0F+100.0F*n+off,y=100.0F+off;
                    reg::vtr::drawBbox(draw,box,{x,y},{x+64,y+64});
                    box.stroke.pattern="none";box.corners="solid";
                    box.cornerWidth=static_cast<float>(n);box.cornerPx=16;
                    reg::vtr::drawBbox(draw,box,{x,y+100},{x+64,y+164});
                }
                // Red 50% underlay on a green frame/markers, including
                // their overlapping spans; then a mixed diagonal crossing.
                reg::vtr::Box box;
                box.stroke.color={0,1,0};box.stroke.width=2;
                box.outlineWidth=2;box.outlineColor={1,0,0};box.outlineAlpha=0.5F;
                box.edgeMarkers="center";box.markerWidth=4;box.markerPx=16;
                reg::vtr::drawBbox(draw,box,{500,300},{564,364});
                box.stroke.pattern="none";box.edgeMarkers="none";
                box.diagonals="solid";box.diagonalWidth=2;
                reg::vtr::drawBbox(draw,box,{600,300},{664,364});
                box.outlineAlpha=0;
                reg::vtr::drawBbox(draw,box,{700,300},{764,364});
                legendVisible=true;
            } else {
            ImGui::SetNextWindowPos({0,0},ImGuiCond_Always);
            ImGui::SetNextWindowSize({static_cast<float>(w),static_cast<float>(h)},
                                     ImGuiCond_Always);
            ImGui::Begin("Reg Telemetry",nullptr,
                ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoMove|
                ImGuiWindowFlags_NoResize|ImGuiWindowFlags_NoSavedSettings);
            if (ImGui::BeginTabBar("telemetry_tabs")) {
                if (ImGui::BeginTabItem("Обзор")) ImGui::EndTabItem();
                if (ImGui::BeginTabItem("Exact Sync")) ImGui::EndTabItem();
                if (ImGui::BeginTabItem("NetImgui")) ImGui::EndTabItem();
                if (ImGui::BeginTabItem("VTR / OSD",nullptr,
                                        ImGuiTabItemFlags_SetSelected)) {
                    legendVisible = true;
                    std::string error;
                    visiblePage=reg::vtr::drawLegend(catalog,error,argv[1],primitives,editor,
                        (rasterEditor||composite)?10:0,composite);
                    ImGui::EndTabItem();
                } else {
                    legendVisible = false;
                }
                if (ImGui::BeginTabItem("События")) ImGui::EndTabItem();
                ImGui::EndTabBar();
            }
            ImGui::End();
            }
            ImGui::Render();
            ImDrawData* data=ImGui::GetDrawData();
            std::printf("VTR screenshot frame=%d legend=%d vertices=%d\n",
                frame,legendVisible?1:0,data!=nullptr?data->TotalVtxCount:0);
            std::fflush(stdout);
            if (!SDL_SetRenderDrawColor(renderer,18,22,30,255) ||
                !SDL_RenderClear(renderer)) {
                std::fprintf(stderr,"SDL renderer: %s\n",SDL_GetError());
                return 2;
            }
            ImGui_ImplSDLRenderer3_RenderDrawData(data,renderer);
            if (!SDL_RenderPresent(renderer)) {
                std::fprintf(stderr,"SDL_RenderPresent: %s\n",SDL_GetError());
                return 2;
            }
        }
        const auto expectedPage=editor?reg::vtr::LegendPage::Editor:(primitives?reg::vtr::LegendPage::Primitives:reg::vtr::LegendPage::Outputs);
        if (!legendVisible || (!raster && !sceneTest && !live && !gt && !launcher && visiblePage!=expectedPage)) {
            std::fprintf(stderr,"VTR tab was never visible; rejecting blank screenshot\n");
            return 3;
        }
        // Count pixels differing from the normal ImGui background in the
        // interior, ignoring borders. A blank shot must fail CI, not pass.
        const auto* pixels=static_cast<const std::uint8_t*>(surface->pixels);
        if(live){
            const auto rgb=[&](int x,int y,int r,int g,int b){
                const auto* p=pixels+static_cast<std::size_t>(y)*surface->pitch+static_cast<std::size_t>(x)*4;
                return std::abs(int(p[0])-r)<=4&&std::abs(int(p[1])-g)<=4&&std::abs(int(p[2])-b)<=4;
            };
            if(!rgb(50,300,18,22,30)||!rgb(50,600,137,11,15)||!rgb(275,780,0,255,0)){
                std::fprintf(stderr,"Live/replay pixel regression failed\n");return 3;
            }
        }
        if(gt){
            // Distinct colors must actually reach the plot interior, not
            // merely the labels above it. Tolerate backend quantization.
            std::size_t orange=0,green=0;
            for(int y=100;y<h-40;++y)for(int x=70;x<w-30;++x){
                const auto* p=pixels+static_cast<std::size_t>(y)*surface->pitch+static_cast<std::size_t>(x)*4;
                if(p[0]>220&&p[1]>100&&p[1]<180&&p[2]<80)++orange;
                if(p[0]<90&&p[1]>210&&p[2]>100&&p[2]<190)++green;
            }
            if(orange<20||green<20)return 3;
        }
        if(sceneTest) {
            const auto color=[&](int x,int y,int r,int g,int b) {
                const auto* p=pixels+static_cast<std::size_t>(y)*surface->pitch+static_cast<std::size_t>(x)*4;
                if(std::abs(int(p[0])-r)>4||std::abs(int(p[1])-g)>4||std::abs(int(p[2])-b)>4) {
                    std::fprintf(stderr,"Scene pixel %d,%d = %d,%d,%d expected %d,%d,%d\n",x,y,p[0],p[1],p[2],r,g,b);
                    return false;
                }
                return true;
            };
            // Same geometry, different z-order; partial coverage, transparent
            // cell and exact-key rejection are independently sampled.
            if(!color(175,175,0,255,0)||!color(475,175,128,127,0)||
               !color(125,125,137,11,15)||!color(125,275,77,16,22)||
               !color(275,125,18,22,30)||!color(775,175,18,22,30)) return 3;
            std::puts("VTR mixed scene raster/vector pixel regression PASS");
        }
        if(raster) {
            // RGBA32 guarantees byte order R,G,B,A. Check the entire
            // reference stroke, not just a few sample pixels.
            const auto green=[&](int x,int y) {
                const auto* p=pixels+static_cast<std::size_t>(y)*surface->pitch+
                    static_cast<std::size_t>(x)*4;
                return p[1]>200&&p[0]<30&&p[2]<30;
            };
            for(int n=1;n<=4;++n) {
                const int x=30+100*n-(n/2),y=100-(n/2);
                const int outer=64+n;
                for(int row=-1;row<=outer;++row) for(int col=-1;col<=outer;++col) {
                    const bool within=col>=0&&col<outer&&row>=0&&row<outer;
                    const bool inside=col>=n&&col<64&&row>=n&&row<64;
                    const bool expected=within&&!inside;
                    if(green(x+col,y+row)!=expected) {
                        std::fprintf(stderr,"Raster frame width=%d x=%d y=%d expected=%d\n",
                            n,col,row,expected?1:0);
                        return 3;
                    }
                }
                // Check four corner caps and miter squares, away from
                // endpoint rounding differences for odd-width strokes.
                for(int row=0;row<outer;++row) for(int col=0;col<outer;++col) {
                    const bool left=col<n,right=col>=64,top=row<n,bottom=row>=64;
                    const bool nearX=col<15||col>=outer-15;
                    const bool nearY=row<15||row>=outer-15;
                    const bool required=((left||right)&&nearY)||((top||bottom)&&nearX);
                    if(required&&!green(x+col,y+100+row)) {
                        std::fprintf(stderr,"Raster L corner gap width=%d x=%d y=%d\n",n,col,row);
                        return 3;
                    }
                }
            }
            const auto checkColor=[&](int x,int y,int r,int g,int b) {
                const auto* p=pixels+static_cast<std::size_t>(y)*surface->pitch+
                    static_cast<std::size_t>(x)*4;
                if(std::abs(int(p[0])-r)>4||std::abs(int(p[1])-g)>4||
                   std::abs(int(p[2])-b)>4) {
                    std::fprintf(stderr,"Outline color/alpha at %d,%d: got %d,%d,%d expected %d,%d,%d\n",
                        x,y,int(p[0]),int(p[1]),int(p[2]),r,g,b);
                    return false;
                }
                return true;
            };
            // SDL clear is RGB(18,22,30); 50% red -> about (137,11,15).
            // These samples lie outside the green core, but in the underlay.
            if(!checkColor(515,297,137,11,15)||
               !checkColor(532,297,137,11,15)||
               !checkColor(635,332,137,11,15)||
               !checkColor(735,332,18,22,30)) return 3;
            std::printf("VTR pixel raster regression: widths 1..4 and outline alpha union PASS\n");
        }
        const auto* firstRow=pixels+static_cast<std::size_t>(3)*surface->pitch;
        std::uint32_t background=0;
        std::memcpy(&background,firstRow+static_cast<std::size_t>(3)*4,4);
        std::size_t varied=0;
        for (int y=70; y<h-2; y+=3) {
            for (int x=12; x<w-12; x+=3) {
                std::uint32_t pixel=0;
                std::memcpy(&pixel,pixels+static_cast<std::size_t>(y)*surface->pitch+
                            static_cast<std::size_t>(x)*4,4);
                if (pixel!=background) ++varied;
            }
        }
        std::printf("VTR screenshot pixel diversity=%zu (sampled)\n",varied);
        if (!raster && !sceneTest && !live && varied<1500) {
            std::fprintf(stderr,"VTR screenshot blank; failing visual smoke test\n");
            return 3;
        }
        if(!SDL_SaveBMP(surface,argv[2])) {
            std::fprintf(stderr,"SDL_SaveBMP: %s\n",SDL_GetError());
            return 2;
        }
        ImGui_ImplSDLRenderer3_Shutdown();
        if(gt)ImPlot::DestroyContext();
        ImGui::DestroyContext();
        SDL_DestroyRenderer(renderer);
        SDL_DestroySurface(surface);
        SDL_Quit();
        std::printf("Saved offline VTR legend: %s\n",argv[2]);
        return 0;
    } catch(const std::exception& e) {
        std::fprintf(stderr,"vtr_legend_snapshot: %s\n",e.what());
        return 1;
    }
}
