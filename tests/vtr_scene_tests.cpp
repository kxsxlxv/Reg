#include "vtr/VtrScene.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>
using namespace reg::vtr;
void require(bool b,const char* msg) { if(!b) throw std::runtime_error(msg); }
int main() {
    try {
        Catalog c;c.hash=23;c.outputs.resize(4);
        c.outputs[0].id=30;c.outputs[0].geometry="bbox";c.outputs[0].zOrder=10;
        c.outputs[1].id=10;c.outputs[1].geometry="mask";c.outputs[1].zOrder=10;
        c.outputs[2].id=20;c.outputs[2].geometry="polyline";c.outputs[2].zOrder=-1;
        c.outputs[3].id=40;c.outputs[3].geometry="heatmap";c.outputs[3].visible=false;
        Scene s{{11,42},23,1920,1080,{
            {30,SceneBox{{10,20},{100,200},"A"}},
            {10,SceneRaster{2,2,{0,255,128,64}}},
            {20,ScenePath{{{1,2},{30,40}}}},
            {30,SceneBox{{20,30},{110,210},"B"}},
            {40,SceneRaster{1,1,{128}}}}};
        const auto p=planScene(s,c,s.key);
        require(p&&p->size()==4&&(*p)[0].itemIndex==2&&(*p)[1].itemIndex==1&&
            (*p)[2].itemIndex==0&&(*p)[3].itemIndex==3,"mixed ordering / stable same-output order");
        require(!planScene(s,c,{11,41})&&!planScene(s,c,{12,42}),"wrong frame accepted");
        auto different=c;different.hash++;
        require(!planScene(s,different,s.key),"wrong dictionary accepted");
        auto reject=[&](auto modify,const char* msg) {
            auto bad=s;modify(bad);require(!planScene(bad,c,bad.key),msg);
        };
        reject([](auto& b){b.width=0;},"zero dimensions");
        reject([](auto& b){b.height=kSceneMaxDimension+1;},"oversize dimensions");
        reject([](auto& b){b.items[0].outputId=99;},"unknown output");
        reject([](auto& b){b.items[0].geometry=SceneMarker{{1,2}};},"type mismatch");
        reject([](auto& b){std::get<SceneBox>(b.items[0].geometry).min.x=200;},"inverted box");
        reject([](auto& b){std::get<SceneBox>(b.items[0].geometry).min.y=
            std::numeric_limits<float>::quiet_NaN();},"NaN");
        reject([](auto& b){std::get<SceneBox>(b.items[0].geometry).label.assign(kSceneMaxTextBytes+1,'x');},"oversize text");
        reject([](auto& b){std::get<ScenePath>(b.items[2].geometry).points.resize(kSceneMaxPoints+1);},"oversize path");
        reject([](auto& b){std::get<SceneBox>(b.items[0].geometry).label=std::string("A\0B",3);},"embedded NUL");
        reject([](auto& b){std::get<SceneBox>(b.items[0].geometry).max.x=
            std::numeric_limits<float>::infinity();},"infinity");
        reject([](auto& b){
            b.items.clear();
            for(int i=0;i<17;++i)
                b.items.push_back({20,ScenePath{std::vector<ScenePoint>(kSceneMaxPoints)}});
        },"aggregate point budget");
        reject([](auto& b){std::get<SceneRaster>(b.items[1].geometry).samples.pop_back();},"short raster");
        reject([](auto& b){std::get<SceneRaster>(b.items[4].geometry).width=0;},"invalid hidden resource");
        reject([](auto& b){b.items.resize(kSceneMaxItems+1);},"too many items");
        reject([](auto& b){
            b.items[1].geometry=SceneRaster{4096,4096,std::vector<std::uint8_t>(kSceneMaxRasterBytes)};
        },"aggregate raster budget");
        different=c;different.outputs.push_back(c.outputs.front());
        require(!planScene(s,different,s.key),"duplicate output ID");
        auto empty=s;empty.items.clear();
        require(planScene(empty,c,s.key)&&planScene(empty,c,s.key)->empty(),"empty scene");
        for(auto& o:c.outputs)o.visible=false;
        require(planScene(s,c,s.key)&&planScene(s,c,s.key)->empty(),"all hidden");
        // Exercise all other vector geometry tags, and enforce circle radii.
        for(const auto* g:{"line","arrow","polygon","circle","ellipse","point","text"}) {
            Catalog cat;cat.hash=1;Output o;o.id=1;o.geometry=g;cat.outputs.push_back(o);
            Scene a{{1,2},1,100,100,{}};
            const std::string kind=g;
            SceneGeometry payload=ScenePath{{{0,0},{10,10}}};
            if(kind=="polygon") payload=ScenePath{{{0,0},{10,0},{0,10}}};
            if(kind=="circle"||kind=="ellipse") payload=SceneEllipse{{10,10},3,kind=="circle"?3.0F:4.0F};
            if(kind=="point")payload=SceneMarker{{10,10}};
            if(kind=="text")payload=SceneText{{10,10},"test"};
            a.items.push_back({1,payload});
            require(planScene(a,cat,a.key).has_value(),"valid vector rejected");
        }
        std::cout<<"VTR scene: frame, dictionary, geometry, budgets and mixed order PASS\n";
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
