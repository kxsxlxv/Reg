#include "render/GtRangeDashboard.hpp"
#include "render/Cvm1SemanticStyle.hpp"

#include <SDL3/SDL.h>
#include <imgui.h>
#include <implot.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace reg::render {
namespace {
using Clock = std::chrono::steady_clock;

constexpr ImVec4 kDefaultLine{0.26F, 0.79F, 1.0F, 1.0F};
constexpr ImVec4 kDefaultDetection{1.0F, 0.72F, 0.28F, 1.0F};
constexpr ImVec4 kDefaultTracking{0.49F, 0.97F, 0.62F, 1.0F};
constexpr ImVec4 kDefaultOther{0.69F, 0.59F, 1.0F, 1.0F};

double secondsBetween(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double>(a - b).count();
}

ImVec4 parseHex(std::string_view hex, ImVec4 fallback) {
    if (hex.size() != 7 || hex[0] != '#')
        return fallback;
    auto digit = [](char ch) {
        if (ch >= '0' && ch <= '9') return static_cast<int>(ch - '0');
        if (ch >= 'A' && ch <= 'F') return static_cast<int>(ch - 'A') + 10;
        if (ch >= 'a' && ch <= 'f') return static_cast<int>(ch - 'a') + 10;
        return -1;
    };
    unsigned rgb[3]{};
    for (int i = 0; i < 3; ++i) {
        const int hi = digit(hex[1 + i * 2]);
        const int lo = digit(hex[2 + i * 2]);
        if (hi < 0 || lo < 0) return fallback;
        rgb[i] = static_cast<unsigned>(hi * 16 + lo);
    }
    return ImVec4(rgb[0] / 255.0F, rgb[1] / 255.0F,
                  rgb[2] / 255.0F, 1.0F);
}

struct ChartSettings {
    double windowSeconds{60.0};
    double gapSeconds{0.4};
    ImVec4 rangeColor{kDefaultLine};
};

std::filesystem::path settingsPath() {
    std::error_code ec;
    auto cwd = std::filesystem::current_path(ec);
    if (!ec && std::filesystem::exists(cwd / "config/gt-range-ui.json", ec))
        return cwd / "config/gt-range-ui.json";
    if (const char* base = SDL_GetBasePath(); base != nullptr)
        return std::filesystem::path(base) / "config/gt-range-ui.json";
    return "config/gt-range-ui.json";
}

double frameOffset(std::uint64_t id, std::uint64_t origin) {
    return id >= origin ? static_cast<double>(id-origin)
                        : -static_cast<double>(origin-id);
}

std::uint64_t frameAtOffset(double value,std::uint64_t origin) {
    if(!std::isfinite(value)) return origin;
    const auto magnitude=static_cast<std::uint64_t>(std::min(
        std::abs(value),static_cast<double>(std::numeric_limits<std::int64_t>::max())));
    return value<0
        ? origin-std::min(origin,magnitude)
        : origin+(std::min(magnitude,
            std::numeric_limits<std::uint64_t>::max()-origin));
}

int formatFrameAxis(double value,char* buffer,int size,void* userData) {
    const auto origin=*static_cast<const std::uint64_t*>(userData);
    const std::uint64_t id=frameAtOffset(std::round(value),origin);
    return std::snprintf(buffer,static_cast<std::size_t>(size),"%llu",
                         static_cast<unsigned long long>(id));
}

} // namespace

struct GtRangeDashboard::Impl {
    ChartSettings settings;
    std::filesystem::path path;
    std::filesystem::file_time_type lastModified{};
    bool loadedOnce{false};
    Clock::time_point nextCheck{};
    std::string focusedId;
    int page{};
    std::size_t markersDrawnLastFrame{};
    bool selectingRange{};
    double selectionStart{};

    void reloadConfig(Clock::time_point now) {
        if (now < nextCheck) return;
        nextCheck = now + std::chrono::milliseconds(300);
        const auto resolved = settingsPath();
        std::error_code ec;
        const auto mtime = std::filesystem::last_write_time(resolved, ec);
        if (ec) return; // Sensible defaults when the optional file is absent.
        if (loadedOnce && resolved == path && mtime == lastModified)
            return;

        loadedOnce = true;
        path = resolved;
        lastModified = mtime;
        try {
            std::ifstream stream(path);
            const auto json = nlohmann::json::parse(stream);
            ChartSettings next;
            next.windowSeconds = std::clamp(
                json.value("window_seconds", next.windowSeconds), 5.0, 300.0);
            next.gapSeconds = std::clamp(
                json.value("gap_ms", next.gapSeconds * 1000.0) / 1000.0,
                0.05, 5.0);
            next.rangeColor = parseHex(
                json.value("range_color", std::string("#43C9FF")),
                kDefaultLine);
            settings = std::move(next);
        } catch (const std::exception& e) {
            // Never crash the renderer or discard the last valid settings.
            std::cerr << "[gt-chart] invalid config " << path.string()
                      << ": " << e.what() << '\n';
        }
    }

    void plotCard(const telemetry::GtRangeTrack& track,
                  float height,
                  Clock::time_point anchor,
                  bool paused,
                  GtRangeViewSettings& view,
                  std::uint64_t frameOrigin,
                  std::uint64_t activeEpoch) {
        ImGui::PushID(track.id.c_str());
        constexpr ImGuiWindowFlags noScroll =
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        if (ImGui::BeginChild("gt_card", ImVec2(-1.0F, height),
                              ImGuiChildFlags_Borders, noScroll)) {
            ImGui::TextColored(settings.rangeColor,
                "%s", track.id.c_str());
            ImGui::SameLine();
            ImGui::TextDisabled("  %.2f м", track.latestMeters);
            ImGui::SameLine();
            ImGui::TextDisabled("  CV: %zu", track.matches.size());
            if (!focusedId.empty() && focusedId == track.id) {
                ImGui::SameLine();
                ImGui::TextDisabled("  [нажмите для возврата]");
            }

            const float graphHeight =
                std::max(60.0F, ImGui::GetContentRegionAvail().y);
            if (ImPlot::BeginPlot("##gt_range", ImVec2(-1.0F, graphHeight),
                                  ImPlotFlags_NoTitle | ImPlotFlags_NoLegend)) {
                ImPlot::SetupAxis(ImAxis_X1, view.frameAxis ? "Кадр" : "сек",
                                  ImPlotAxisFlags_NoMenus);
                if(view.frameAxis) {
                    ImPlot::SetupAxisFormat(ImAxis_X1,formatFrameAxis,&frameOrigin);
                    ImPlot::SetupAxisLimits(ImAxis_X1,
                        view.manual && paused
                            ? frameOffset(view.fromFrame,frameOrigin)
                            : -static_cast<double>(view.windowFrames),
                        view.manual && paused
                            ? frameOffset(view.toFrame,frameOrigin) : 0.0,
                        ImPlotCond_Always);
                } else {
                    ImPlot::SetupAxisLimits(ImAxis_X1,
                        view.manual && paused ? view.fromSeconds : -view.windowSeconds,
                        view.manual && paused ? view.toSeconds : 0.0,
                        ImPlotCond_Always);
                }
                ImPlot::SetupAxis(ImAxis_Y1, "м",
                    ImPlotAxisFlags_AutoFit | ImPlotAxisFlags_RangeFit |
                    ImPlotAxisFlags_NoMenus);

                ImPlotSpec lineSpec;
                lineSpec.LineColor = settings.rangeColor;
                lineSpec.LineWeight = 2.0F;
                lineSpec.Flags = ImPlotItemFlags_NoLegend;
                std::vector<double> xs, ys;
                xs.reserve(track.points.size());
                ys.reserve(track.points.size());
                std::size_t segment = 0;
                auto flush = [&]() {
                    const std::string name =
                        "##distance_" + std::to_string(segment++);
                    if (xs.size() > 1) {
                        ImPlot::PlotLine(name.c_str(),
                            xs.data(), ys.data(),
                            static_cast<int>(xs.size()), lineSpec);
                    } else if (xs.size() == 1) {
                        ImPlotSpec single = lineSpec;
                        single.Marker = ImPlotMarker_Circle;
                        single.MarkerSize = 3.0F;
                        ImPlot::PlotScatter(name.c_str(), xs.data(),
                            ys.data(), 1, single);
                    }
                    xs.clear();
                    ys.clear();
                };
                Clock::time_point previous{};
                for (const auto& sample : track.points) {
                    if(view.frameAxis && sample.frame.streamEpoch!=activeEpoch) {
                        if(!xs.empty()) flush();
                        continue;
                    }
                    const double t=view.frameAxis
                        ? frameOffset(sample.frame.frameId,frameOrigin)
                        : secondsBetween(sample.time,anchor);
                    if (!view.manual && (view.frameAxis
                            ? (t < -static_cast<double>(view.windowFrames) || t>0.0)
                            : (t < -view.windowSeconds || t>0.0))) {
                        if(!xs.empty()) flush();
                        continue;
                    }
                    if (!xs.empty() &&
                        secondsBetween(sample.time, previous) >
                        settings.gapSeconds) flush();
                    xs.push_back(t);
                    ys.push_back(sample.meters);
                    previous = sample.time;
                }
                flush();

                const bool legacy=std::any_of(track.matches.begin(),track.matches.end(),
                    [](const auto& m){return !m.vtrStyle;});
                const auto palette = legacy?cvm1::current():nullptr;
                for (std::size_t group = 0;
                     palette && group < cvm1::kStyleCount; ++group) {
                    std::vector<double> mx, my;
                    for (const auto& m : track.matches) {
                        if(m.vtrStyle)continue;
                        if(view.frameAxis && m.frame.streamEpoch!=activeEpoch)
                            continue;
                        const double x=view.frameAxis
                            ? frameOffset(m.frame.frameId,frameOrigin)
                            : secondsBetween(m.time,anchor);
                        if ((!view.manual && (view.frameAxis
                                ? (x < -static_cast<double>(view.windowFrames) || x>0.0)
                                : (x < -view.windowSeconds || x>0.0))) ||
                            cvm1::Palette::index(palette->resolve(m.flags)) != group ||
                            !palette->style(m.flags).visible)
                            continue;
                        mx.push_back(x);
                        my.push_back(m.meters);
                    }
                    if (mx.empty()) continue;
                    markersDrawnLastFrame += mx.size();
                    const auto& style = palette->styles[group];
                    const ImVec4 color(style.color.r, style.color.g,
                                       style.color.b, style.color.a);
                    ImPlotSpec marker;
                    marker.LineColor = color;
                    marker.MarkerLineColor = color;
                    marker.MarkerFillColor = color;
                    marker.Marker = style.pattern == cvm1::Pattern::dashed
                        ? ImPlotMarker_Cross : (style.pattern == cvm1::Pattern::corners
                        ? ImPlotMarker_Square : ImPlotMarker_Diamond);
                    marker.MarkerSize = style.markerSize;
                    marker.Flags = ImPlotItemFlags_NoLegend;
                    const std::string label =
                        "##cv_group_" + std::to_string(group);
                    ImPlot::PlotScatter(label.c_str(),
                        mx.data(), my.data(), static_cast<int>(mx.size()), marker);
                }

                struct Series {const telemetry::VtrMarkerStyle* style{};std::vector<double> x,y;};
                std::map<std::uint16_t,Series> series;
                for(const auto& m:track.matches) {
                    if(!m.vtrStyle||(view.frameAxis&&m.frame.streamEpoch!=activeEpoch))continue;
                    const double x=view.frameAxis?frameOffset(m.frame.frameId,frameOrigin):secondsBetween(m.time,anchor);
                    if(!view.manual&&(view.frameAxis?(x < -static_cast<double>(view.windowFrames)||x>0):
                        (x < -view.windowSeconds||x>0)))continue;
                    auto& group=series[m.vtrStyle->outputId];group.style=&*m.vtrStyle;
                    group.x.push_back(x);group.y.push_back(m.meters);
                }
                std::size_t remaining=series.size();
                for(const auto& [id,group]:series){
                    --remaining;
                    const auto& style=*group.style;
                    const ImVec4 color(style.color.r,style.color.g,style.color.b,1);
                    ImPlotSpec marker;
                    marker.LineColor=color;marker.MarkerLineColor=color;
                    // Independent outputs can share exactly the same x/y.
                    // Outer outlines remain visible around smaller inner
                    // markers; never jitter a true frame/time/range sample.
                    marker.MarkerFillColor=remaining?ImVec4(color.x,color.y,color.z,0):color;
                    marker.Marker=style.dashed?ImPlotMarker_Cross:style.corners?ImPlotMarker_Square:ImPlotMarker_Diamond;
                    marker.MarkerSize=4.0F+2.0F*static_cast<float>(std::min<std::size_t>(remaining,3));
                    marker.Flags=ImPlotItemFlags_NoLegend;
                    const auto name="##vtr_output_"+std::to_string(id);
                    ImPlot::PlotScatter(name.c_str(),group.x.data(),group.y.data(),static_cast<int>(group.x.size()),marker);
                    markersDrawnLastFrame+=group.x.size();
                }

                if (paused && ImPlot::IsPlotHovered() &&
                    !ImGui::GetIO().KeyCtrl) {
                    // Zoom about cursor and middle-drag pan share the same X
                    // bounds across all object plots (not independent ImPlot state).
                    const auto mouse=ImPlot::GetPlotMousePos();
                    const double from=view.manual
                        ? (view.frameAxis?frameOffset(view.fromFrame,frameOrigin)
                                          :view.fromSeconds)
                        : (view.frameAxis?-static_cast<double>(view.windowFrames)
                                          :-view.windowSeconds);
                    const double to=view.manual
                        ? (view.frameAxis?frameOffset(view.toFrame,frameOrigin)
                                          :view.toSeconds) : 0.0;
                    double left=from,right=to;
                    const float wheel=ImGui::GetIO().MouseWheel;
                    if(wheel!=0.0F) {
                        const double factor=std::pow(0.85,static_cast<double>(wheel));
                        left=mouse.x+(left-mouse.x)*factor;
                        right=mouse.x+(right-mouse.x)*factor;
                    } else if(ImGui::IsMouseDragging(ImGuiMouseButton_Middle)) {
                        const auto bounds=ImPlot::GetPlotLimits();
                        const auto p0=ImPlot::PlotToPixels(bounds.X.Min,mouse.y);
                        const auto p1=ImPlot::PlotToPixels(bounds.X.Max,mouse.y);
                        const double width=static_cast<double>(p1.x-p0.x);
                        if(width>1.0) {
                            const double delta=ImGui::GetIO().MouseDelta.x*
                                (to-from)/width;
                            left-=delta;
                            right-=delta;
                        }
                    }
                    if(left!=from || right!=to) {
                        view.manual=true;
                        if(view.frameAxis) {
                            view.fromFrame=frameAtOffset(std::floor(left),frameOrigin);
                            view.toFrame=frameAtOffset(std::ceil(right),frameOrigin);
                            if(view.fromFrame>=view.toFrame &&
                               view.toFrame<std::numeric_limits<std::uint64_t>::max())
                                ++view.toFrame;
                        } else {
                            view.fromSeconds=left;
                            view.toSeconds=right;
                        }
                    }
                }
                if (ImPlot::IsPlotHovered()) {
                    // Ctrl+left drag selects one X range for every GT object.
                    // This never modifies the camera frame/metadata pipeline.
                    if(paused && ImGui::GetIO().KeyCtrl &&
                       ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        selectingRange=true;
                        selectionStart=ImPlot::GetPlotMousePos().x;
                    }
                    if(selectingRange && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                        const auto limits=ImPlot::GetPlotLimits();
                        const double mouseX=ImPlot::GetPlotMousePos().x;
                        const ImVec2 cornerA=ImPlot::PlotToPixels(
                            selectionStart,limits.Y.Min);
                        const ImVec2 cornerB=ImPlot::PlotToPixels(
                            mouseX,limits.Y.Max);
                        ImGui::GetWindowDrawList()->AddRectFilled(
                            ImVec2(std::min(cornerA.x,cornerB.x),cornerB.y),
                            ImVec2(std::max(cornerA.x,cornerB.x),cornerA.y),
                            IM_COL32(70,150,250,48));
                    }
                    if(selectingRange && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                        selectingRange=false;
                        const double finish=ImPlot::GetPlotMousePos().x;
                        if(std::abs(finish-selectionStart)>1.0e-4) {
                            const double lo=std::min(finish,selectionStart);
                            const double hi=std::max(finish,selectionStart);
                            view.manual=true;
                            if(view.frameAxis) {
                                view.fromFrame=frameAtOffset(std::floor(lo),frameOrigin);
                                view.toFrame=frameAtOffset(std::ceil(hi),frameOrigin);
                                if(view.fromFrame>=view.toFrame &&
                                   view.toFrame<std::numeric_limits<std::uint64_t>::max())
                                    ++view.toFrame;
                            } else {
                                view.fromSeconds=lo;
                                view.toSeconds=hi;
                            }
                        }
                    }
                    const ImVec2 mouse = ImGui::GetMousePos();
                    double nearest = std::numeric_limits<double>::infinity();
                    const telemetry::GtRangePoint* nearestPoint = nullptr;
                    const telemetry::GtCvMatch* nearestHit = nullptr;
                    // Pixel-space hit testing avoids reporting a value far
                    // from the pointer on a sparse curve.
                    for (const auto& sample : track.points) {
                        if(view.frameAxis && sample.frame.streamEpoch!=activeEpoch)
                            continue;
                        const double t=view.frameAxis
                            ? frameOffset(sample.frame.frameId,frameOrigin)
                            : secondsBetween(sample.time,anchor);
                        const ImVec2 pix = ImPlot::PlotToPixels(t, sample.meters);
                        const double dx = pix.x - mouse.x, dy = pix.y - mouse.y;
                        const double d = dx * dx + dy * dy;
                        if (d < nearest) {
                            nearest = d;
                            nearestPoint = &sample;
                            nearestHit = nullptr;
                        }
                    }
                    for (const auto& hit : track.matches) {
                        if(view.frameAxis && hit.frame.streamEpoch!=activeEpoch)
                            continue;
                        const double t=view.frameAxis
                            ? frameOffset(hit.frame.frameId,frameOrigin)
                            : secondsBetween(hit.time,anchor);
                        const ImVec2 pix = ImPlot::PlotToPixels(t, hit.meters);
                        const double dx = pix.x - mouse.x, dy = pix.y - mouse.y;
                        const double d = dx * dx + dy * dy;
                        // A CV marker lies exactly on a GT measurement:
                        // prefer the marker over the equal-distance GT point.
                        if (d <= nearest) {
                            nearest = d;
                            nearestPoint = nullptr;
                            nearestHit = &hit;
                        }
                    }
                    if (nearest < 196.0) { // 14 px cursor tolerance
                        ImGui::BeginTooltip();
                        ImGui::TextUnformatted(track.id.c_str());
                        if (nearestHit) {
                            if(nearestHit->vtrStyle){
                                const auto& style=*nearestHit->vtrStyle;
                                ImGui::TextColored(ImVec4(style.color.r,style.color.g,style.color.b,1),
                                    "#%u %s",static_cast<unsigned>(style.outputId),style.name.c_str());
                            }else{
                                const auto& style = cvm1::current()->style(nearestHit->flags);
                                ImGui::TextColored(ImVec4(style.color.r, style.color.g,
                                    style.color.b, style.color.a), "%s", style.label.c_str());
                            }
                            ImGui::Text("GT: %.2f м", nearestHit->meters);
                            if (nearestHit->vtrStyle?nearestHit->vtrStyle->scope==vtr::IdScope::FrameLocal:
                                cvm1::isEphemeralId(nearestHit->trackId))
                                ImGui::Text("CV frame-local ID  class: %u",
                                    static_cast<unsigned>(nearestHit->classId));
                            else
                                ImGui::Text("CV ID: %llu  class: %u",
                                    static_cast<unsigned long long>(nearestHit->trackId),
                                    static_cast<unsigned>(nearestHit->classId));
                            ImGui::Text("IoU: %.3f   confidence: %.3f",
                                nearestHit->iou, static_cast<double>(nearestHit->confidence));
                            ImGui::Text("CV coverage: %.3f / GT coverage: %.3f",nearestHit->overlaps.predictionCoverage,nearestHit->overlaps.gtCoverage);
                            ImGui::Text("Match: %s (%.2f)",telemetry::kGtMatchModeNames[static_cast<int>(nearestHit->policy.mode)],nearestHit->policy.threshold);
                            ImGui::Text("Кадр: %llu",
                                static_cast<unsigned long long>(nearestHit->frame.frameId));
                            if(nearestHit->vtrStyle){
                                const auto& semantic=*nearestHit->vtrStyle;
                                constexpr const char* lifecycle[]={"unspecified","tentative","confirmed","lost"};
                                constexpr const char* geometry[]={"observed","propagated","predicted","held"};
                                ImGui::Text("%s / %s%s%s%s",lifecycle[static_cast<unsigned>(semantic.lifecycle)],
                                    geometry[static_cast<unsigned>(semantic.geometry)],
                                    semantic.detector?" / detector":"",semantic.selected?" / selected":"",
                                    semantic.weak?" / weak":"");
                                std::size_t extra=0;
                                for(const auto& other:track.matches){
                                    if(&other==nearestHit||!other.vtrStyle||other.frame!=nearestHit->frame)continue;
                                    if(extra++>=8)continue;
                                    const auto& style=*other.vtrStyle;
                                    ImGui::TextColored(ImVec4(style.color.r,style.color.g,style.color.b,1),
                                        "#%u %s  IoU %.2f / conf %.2f",static_cast<unsigned>(style.outputId),
                                        style.name.c_str(),other.iou,static_cast<double>(other.confidence));
                                }
                                if(extra>8)ImGui::TextDisabled("+%zu",extra-8);
                            }
                        } else if (nearestPoint) {
                            ImGui::Text("GT: %.2f м", nearestPoint->meters);
                            ImGui::Text("Кадр: %llu",
                                static_cast<unsigned long long>(nearestPoint->frame.frameId));
                        }
                        ImGui::EndTooltip();
                    }
                    if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                        !ImGui::GetIO().KeyCtrl) {
                        focusedId = focusedId == track.id ? "" : track.id;
                        page = 0;
                    }
                }
                ImPlot::EndPlot();
            }
        }
        ImGui::EndChild();
        ImGui::PopID();
    }

    void draw(const std::vector<telemetry::GtRangeTrack>& tracks,
              const telemetry::Counters& counters,
              const telemetry::GtCvDiagnostics& diagnostics,
              Clock::time_point anchor,
              bool paused,
              GtRangeViewSettings& view) {
        reloadConfig(Clock::now());
        markersDrawnLastFrame = 0;
        std::uint64_t frameOrigin=0,activeEpoch=0;
        Clock::time_point newest{};
        for(const auto& track:tracks)
            if(!track.points.empty() && track.points.back().time>=newest) {
                newest=track.points.back().time;
                activeEpoch=track.points.back().frame.streamEpoch;
                frameOrigin=track.points.back().frame.frameId;
            }

        if (tracks.empty()) {
            ImGui::TextDisabled("Нет данных дальности");
            return;
        }
        if (!focusedId.empty() &&
            std::none_of(tracks.begin(), tracks.end(), [&](const auto& t) {
                return t.id == focusedId;
            })) focusedId.clear();

        // A fixed-size viewport, one column, no vertical scrollbars. Paging is
        // necessary when the number of tracks exceeds physical monitor height.
        const float fullHeight = std::max(70.0F, ImGui::GetContentRegionAvail().y);
        const int capacity = focusedId.empty()
            ? std::max(1, static_cast<int>((fullHeight - 28.0F) / 145.0F))
            : 1;
        const int total = static_cast<int>(tracks.size());
        const int pages = std::max(1, (total + capacity - 1) / capacity);
        page = std::clamp(page, 0, pages - 1);

        if (focusedId.empty() && pages > 1) {
            if (ImGui::SmallButton("<") && page > 0) --page;
            ImGui::SameLine();
            ImGui::Text("%d / %d  (%d объектов)", page + 1, pages, total);
            ImGui::SameLine();
            if (ImGui::SmallButton(">") && page + 1 < pages) ++page;
        }

        constexpr ImGuiWindowFlags noScroll =
            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        if (ImGui::BeginChild("gt_range_cards", ImVec2(-1.0F, -1.0F),
                              ImGuiChildFlags_None, noScroll)) {
            const auto avail = ImGui::GetContentRegionAvail();
            const int first = page * capacity;
            const int end = std::min(total, first + capacity);
            const int count = focusedId.empty() ? end - first : 1;
            const float spacing = ImGui::GetStyle().ItemSpacing.y;
            const float itemHeight = std::max(
                80.0F, (avail.y - spacing * (count - 1)) / count);
            if (!focusedId.empty()) {
                for (const auto& track : tracks) {
                    if (track.id == focusedId) {
                        plotCard(track,itemHeight,anchor,paused,view,
                                 frameOrigin,activeEpoch);
                        break;
                    }
                }
            } else {
                for (int i = first; i < end; ++i)
                    plotCard(tracks[static_cast<std::size_t>(i)],
                             itemHeight,anchor,paused,view,frameOrigin,activeEpoch);
            }
        }
        ImGui::EndChild();
    }
};

GtRangeDashboard::GtRangeDashboard() : impl_(std::make_unique<Impl>()) {}
GtRangeDashboard::~GtRangeDashboard() = default;

void GtRangeDashboard::draw(
    const std::vector<telemetry::GtRangeTrack>& tracks,
    const telemetry::Counters& counters,
    const telemetry::GtCvDiagnostics& diagnostics,
    Clock::time_point anchor,
    bool paused,
    GtRangeViewSettings& view) {
    impl_->draw(tracks,counters,diagnostics,anchor,paused,view);
}

} // namespace reg::render
