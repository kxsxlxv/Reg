#pragma once

#include <cstdint>
#include <optional>

namespace vision 
{

// идентификатор, назначенный источником видео
struct FrameKey 
{
    std::uint64_t streamEpoch = 0; // идентификатор эпохи исходного видеопотока
    std::uint64_t frameId = 0;     // идентификатор кадра внутри этой эпохи
    bool operator==(const FrameKey &) const = default;
};

struct SourceFrameIdentity
{
    FrameKey key;
    std::uint64_t sourceTimeNs = 0;
    bool operator==(const SourceFrameIdentity &) const = default;
};

// локальный идентификатор внутри приложения, назначенный устройством 
struct FrameIdentity 
{
    std::uint64_t sourceGeneration = 0; // номер локального поколения видеопотока. Изменяется при переключении камеры, переподключении или пересоздании источника
    std::uint64_t localSequence = 0;    // порядковый номер кадра, который устройство получило в текущем поколении. После переключения источника нумерация начинается заново.

    std::optional<FrameKey> sourceKey;
    // Exact producer timestamp. FrameInfo::sourceTime is still GStreamer PTS.
    std::optional<std::uint64_t> sourceTimeNs = std::nullopt;
};

// каким часам принадлежит значение
enum class ClockDomain : std::uint8_t 
{
    sourceMedia,    // время кадра на временной шкале медиапотока, например PTS из GStreamer
    localMonotonic, // время по монотонным часам самого устройства
    utc             // календарное время по системным часам, например Unix timestamp
};

// врепенная метка // для измерений задержки
struct Timestamp 
{
    std::int64_t nanoseconds = 0;                     // значение временной метки в наносекундах
    ClockDomain domain = ClockDomain::localMonotonic; 
};

// формат пикселей исходного изображения
enum class PixelFormat : std::uint8_t 
{
    unknown, // неизвестен
    nv12, // YUV 4:2:0
    rgb8,
    gray8,
    gray16
};


struct FrameInfo 
{
    FrameIdentity identity;

    std::uint32_t width = 0;
    std::uint32_t height = 0;

    PixelFormat pixelFormat = PixelFormat::unknown;

    Timestamp receivedAt; // Момент получения кадра приложением на устройстве
    std::optional<Timestamp> sourceTime;
};


} // namespace vision
