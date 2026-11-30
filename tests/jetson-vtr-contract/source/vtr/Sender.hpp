#pragma once
#include "vtr/VtrWire.hpp"
#include "platform/UdpSender.hpp"
#include <stdexcept>
namespace vision::vtr {
using reg::vtr::Frame;
using reg::vtr::Catalog;
// Generic display/recording transport. Core is deliberately sent before any
// optional raster serialization. No device pointer or GPU dependency here.
class Sender {
public:
    struct Stats {std::uint64_t coreSent{},coreDropped{},rasterSent{},rasterDropped{},datagrams{},bytes{};};
    Sender(Catalog catalog,std::uint64_t session,std::string_view host,std::uint16_t port,
           std::size_t rasterDatagramLimit=256)
        :catalog_(std::move(catalog)),session_(session),socket_(host,port),rasterLimit_(rasterDatagramLimit){
        if(!session_)throw std::invalid_argument("VTR session must be nonzero");
    }
    const Catalog& catalog()const noexcept{return catalog_;}
    bool sendCore(const Frame& core) noexcept {
        try{
            if(core.sessionId!=session_||reg::vtr::wire::hasRaster(core))throw std::invalid_argument("invalid core");
            if(send(reg::vtr::wire::fragment(core,catalog_))){++stats.coreSent;return true;}
        }catch(...){}
        ++stats.coreDropped;return false;
    }
    // Call only after the corresponding core succeeds. Caller owns any
    // scheduling/readback. Hard packet-count cap bounds a raster UDP burst;
    // a batch is never intentionally truncated to fit this cap.
    bool sendRaster(const Frame& raster) noexcept {
        try{
            if(raster.sessionId!=session_||!reg::vtr::wire::rasterOnly(raster))throw std::invalid_argument("invalid raster");
            auto packets=reg::vtr::wire::fragment(raster,catalog_,reg::vtr::wire::Channel::Raster);
            if(packets.size()<=rasterLimit_&&send(packets)){++stats.rasterSent;return true;}
        }catch(...){}
        ++stats.rasterDropped;return false;
    }
    Stats stats;
private:
    bool send(const std::vector<reg::vtr::wire::Bytes>& packets){
        for(const auto& packet:packets){
            if(!socket_.trySend(packet))return false;
            ++stats.datagrams;stats.bytes+=packet.size();
        }
        return true;
    }
    Catalog catalog_;std::uint64_t session_;reg::platform::UdpSender socket_;std::size_t rasterLimit_;
};
}
