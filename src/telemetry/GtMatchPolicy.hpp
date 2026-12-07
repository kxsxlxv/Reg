#pragma once
#include <algorithm>
#include <cmath>
namespace reg::telemetry {
enum class GtMatchMode { Iou, AnyOverlap, PredictionCoverage, GtCoverage };
inline constexpr const char* kGtMatchModeNames[]{"IoU","Любое пересечение","Покрытие CV","Покрытие GT"};
struct GtMatchPolicy { GtMatchMode mode{GtMatchMode::Iou}; double threshold{0.30}; };
inline GtMatchMode sanitizeGtMatchMode(int mode) noexcept {
    return static_cast<GtMatchMode>(std::clamp(mode,0,3));
}
inline GtMatchPolicy sanitizeGtMatchPolicy(GtMatchPolicy p) noexcept {
    p.mode=sanitizeGtMatchMode(static_cast<int>(p.mode));
    p.threshold=std::isfinite(p.threshold)?std::clamp(p.threshold,0.0,1.0):0.30;
    return p;
}
struct GtOverlapScores {
    double iou{},predictionCoverage{},gtCoverage{};
    double score(GtMatchMode mode) const noexcept {
        switch(mode){
        case GtMatchMode::PredictionCoverage:return predictionCoverage;
        case GtMatchMode::GtCoverage:return gtCoverage;
        default:return iou;
        }
    }
    bool accepts(GtMatchPolicy policy) const noexcept {
        return iou>0.0 && (policy.mode==GtMatchMode::AnyOverlap || score(policy.mode)>=policy.threshold);
    }
};
} // namespace reg::telemetry
