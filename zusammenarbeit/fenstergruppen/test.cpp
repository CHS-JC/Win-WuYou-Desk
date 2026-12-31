// Headless calls into WuYou. All geometry, clocks, IDs and events are synthetic.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "ui/stage_way.h"
#include "ui/stage_live.h"
#include "ui/stage_merge.h"
#include "ui/stage_watch.h"
#include "ui/edge_dock_rules.h"
#include "ui/dock_slide.h"
#include "motion.h"
#include <cstdio>
#include <fstream>
#include <set>
#include <string>
#include <stdexcept>
#include <utility>
#include "dock.inc"
using namespace wuyou;
using Rects=std::vector<RECT>;
using Tiles=std::vector<StageTile>;
using Cards=std::vector<StageKeys>;
using std::string;
using std::to_string;
struct Profile {char id; LONG width,height,bar; float scale; int hz; bool right;};
constexpr Profile profiles[]={{'A',2560,1440,138,1,165,true},{'B',1920,1080,100,1.25f,60,false},
    {'C',1366,768,80,1.5f,60,true},{'D',2560,1440,138,1.5f,165,false}};
void row(char profile,const string& kind,int n,const string& key,const string& result,double a=0,double b=0,double c=0,double d=0){
    printf("%c,%s,%d,%s,%s,%.3f,%.3f,%.3f,%.3f\n",profile,kind.c_str(),n,key.c_str(),result.c_str(),a,b,c,d);
}
void check(char id,const string& kind,int n,const string& name,bool ok,double a=0,double b=0,double c=0,double d=0){
    row(id,kind,n,name,ok?"ok":"check",a,b,c,d);
}
LONG width(RECT r){return r.right-r.left;}
LONG height(RECT r){return r.bottom-r.top;}
POINT mid(RECT r){return {(r.left+r.right)/2,(r.top+r.bottom)/2};}
LONG dist(RECT a,RECT b){
    return std::max({std::abs(a.left-b.left),std::abs(a.right-b.right),std::abs(a.top-b.top),std::abs(a.bottom-b.bottom)});
}
bool inside(RECT a,RECT r){return width(r)>0&&height(r)>0&&r.left>=a.left&&r.top>=a.top&&r.right<=a.right&&r.bottom<=a.bottom;}
long long area(RECT r){return 1LL*width(r)*height(r);}
long long overlap(RECT a,RECT b){RECT hit{};return IntersectRect(&hit,&a,&b)?area(hit):0;}
long long maxHit(const Rects& r){
    long long hit=0;
    for(size_t i=0;i<r.size();i++)for(size_t j=0;j<i;j++)hit=std::max(hit,overlap(r[i],r[j]));
    return hit;
}
struct Group {
    Tiles tiles;
    Rects slots,frames;
    std::vector<int> ids;
    bool tight=false;
    string plan="layout";
};
void fit(Group& g,RECT work){
    g.tight=StageCrowded(g.tiles,g.slots);
    g.frames.clear();
    for(size_t i=0;i<g.slots.size();i++){
        const RECT r=StageFit(g.tiles[i],g.slots[i],work);
        g.frames.push_back(r);
        g.tiles[i].at=mid(r);
    }
}
Group makeGroup(int n,int style,RECT work,LONG gap){
    Group g;
    constexpr SIZE shapes[]={{1200,820},{500,950},{980,650},{720,550},{940,930},{640,800}};
    for(int i=0;i<n;++i){
        StageTile t;
        t.own=style==0?SIZE{900,800}:shapes[i%6];
        t.least=style==0?SIZE{200,150}:SIZE{320,230};
        if(style==2&&i==1){ t.fixed=true; t.own={480,360}; }
        if(style==2&&i==2)t.most={850,700};
        if(style==3)t.least={700,470};
        t.at={work.left+(2*i+1)*width(work)/(2*n),work.top+height(work)*(i%2+1)/3};
        g.tiles.push_back(t); g.ids.push_back(i);
    }
    g.slots=StageSlots(g.tiles,work,gap);
    fit(g,work); return g;
}
Group drop(const Group& g,int mask,RECT work,LONG gap){
    Group h; std::vector<char> fixed;
    for(size_t i=0;i<g.ids.size();i++)if(!(mask&(1<<g.ids[i]))){
        h.tiles.push_back(g.tiles[i]); h.ids.push_back(g.ids[i]); h.slots.push_back(g.slots[i]);
        fixed.push_back(char(g.tiles[i].fixed||g.tiles[i].most.cx>0));
    }
    if(h.ids.empty()){h.plan="empty";return h;}
    if(h.ids.size()==1){
        // GoHome needs an actual saved frame. Here the fixture supplies a known centred one.
        h.plan="home";auto t=h.tiles[0];
        LONG w=std::min(t.own.cx,width(work)),z=std::min(t.own.cy,height(work));
        POINT p=mid(work);
        RECT r{p.x-w/2,p.y-z/2,p.x-w/2+w,p.y-z/2+z};
        h.frames=h.slots={r}; return h;
    }
    auto local=StageCloseUp(h.slots,work,fixed,gap);
    if(local&&!StageCrowded(h.tiles,*local)){ h.plan="local";h.slots=*local; }
    else {h.plan="replan";h.slots=StageSlots(h.tiles,work,gap);}
    fit(h,work);return h;
}
string outcome(const Group& g,RECT a){
    if(g.frames.size()!=g.ids.size())return "count";
    for(size_t i=0;i<g.frames.size();i++){
        RECT r=g.frames[i]; auto t=g.tiles[i];
        if(!inside(a,r))return "bounds";
        if(t.fixed&&(width(r)!=t.own.cx||height(r)!=t.own.cy))return "fixed";
        if(!t.fixed&&(width(r)<t.least.cx||height(r)<t.least.cy))return g.tight?"tightMin":"minimum";
    }
    if(maxHit(g.frames))return g.tight?"tightOverlap":"overlap";
    return g.tight?"tight":"ok";
}
long long holes(const Rects& slots,RECT a,LONG gap){
    auto wide=[gap](RECT r){return 1LL*(width(r)+gap)*(height(r)+gap);};
    long long missing=wide(a);
    for(auto r:slots)missing-=wide(r);
    return missing;
}
std::ofstream trace("trace.csv",std::ios::binary);
struct Flow {LONG jump=0; double pause=0; long long hit=0; int crowded=0;};
Flow animate(const Rects& from,const Rects& to,int hz,bool bar,bool delayed,bool expanding,bool linked,bool record){
    std::vector<StageFromTo> all;
    const auto slide=[&](size_t i){return bar||std::abs(width(from[i])-width(to[i]))>kSlidePx||std::abs(height(from[i])-height(to[i]))>kSlidePx;};
    for(size_t i=0;i<to.size();i++)if(slide(i)&&dist(from[i],to[i]))all.push_back({from[i],to[i]});
    if(record){
        trace<<"mode,ms,B_left,B_top,B_right,B_bottom,C_left,C_top,C_right,C_bottom,overlap_px2\n";
    }
    const auto way=bar?StageWay{}:StageWayOf(all);
    const double ms=bar?(expanding?motion::kBarOutMs:motion::kBarInMs):kSlideMs*(way.two?StageWay::kLonger:1.);
    const double dt=1000./hz;
    Flow f;
    Rects prev=from;
    std::vector<double> elapsed(to.size()),last(to.size());
    std::vector<StageElastic> springs(to.size());
    for(int j=1;j<=200;j++){
        bool done=true; Rects now;
        for(size_t i=0;i<to.size();i++){
            const double step=delayed&&i==0?springs[i].Step(dt,j*dt>=260):dt;
            elapsed[i]+=step;
            const float t=float(std::min(1.,elapsed[i]/(linked?kSlideMs:slide(i)?ms:kGlideMs)));
            const RECT r=bar?StageRectAt(from[i],to[i],motion::BarSlide(t)):StageWayAt({from[i],to[i]},linked||!slide(i)?StageWay{}:way,t);
            if(t<1)done=false;
            LONG by=dist(r,prev[i]);
            if(by){
                if(dist(prev[i],to[i])>1) f.pause=std::max(f.pause,j*dt-last[i]);
                last[i]=j*dt; f.jump=std::max(f.jump,by);
            }
            now.push_back(r);
        }
        if(record){
            trace<<"original,"<<j*dt;
            for(auto r:now)trace<<","<<r.left<<","<<r.top<<","<<r.right<<","<<r.bottom;
            trace<<","<<maxHit(now)<<"\n";
        }
        f.hit=std::max(f.hit,maxHit(now)); f.crowded+=int(StageOverlap(now));
        prev=now;
        if(done){
            for(size_t i=0;i<to.size();i++)if(dist(now[i],to[i]))throw std::runtime_error("endpoint");
            return f;
        }
    }
    throw std::runtime_error("motion timeout");
}
void transition(Profile p,const string& kind,int n,const string& key,const Rects& a,const Rects& b,bool bar=false,bool slow=false,bool bigger=true){
    if(a.size()!=b.size()||a.empty())throw std::runtime_error("input");
    const auto f=animate(a,b,p.hz,bar,slow,bigger,false,p.id=='A'&&kind=="closeMotion"&&n==3&&key=="2_A");
    if(kind=="closeMotion"){
        const auto alt=animate(a,b,p.hz,false,false,false,true,false);
        row(p.id,"control",n,key,alt.crowded?"cross4":alt.hit?"cross":"ok",alt.jump,alt.pause,double(alt.hit),alt.crowded);
    }
    row(p.id,kind,n,key,maxHit(a)||maxHit(b)?"endOverlap":f.crowded?"cross4":f.hit?"cross":"ok",f.jump,f.pause,double(f.hit),f.crowded);
}
void closures(Profile p,int n,int style,const Group& g,RECT work,LONG gap){
    const string label=to_string(style)+"_";
    for(int mask=1;mask<(1<<n);mask++){
        const Group h=drop(g,mask,work,gap);
        Rects from;
        int moved=0;string key=label;
        for(int i=0;i<n;i++)if(mask&(1<<i))key+=char('A'+i);
        for(size_t i=0;i<h.ids.size();i++){
            from.push_back(g.frames[h.ids[i]]); moved+=int(dist(from.back(),h.frames[i])!=0);
        }
        auto state=outcome(h,work);
        const auto missing=h.ids.size()>1?holes(h.slots,work,gap):0;
        row(p.id,"close_"+h.plan,n,key,state,double(h.ids.size()),moved,double(maxHit(h.frames)),double(missing));
        if(h.ids.size()>=2 && !g.tight && !h.tight && !maxHit(from)&&state=="ok"&&moved)
            transition(p,"closeMotion",n,key,from,h.frames);
        if(h.ids.size()==g.ids.size()-1&&n>=4){
            for(int j:h.ids){
                auto twice=drop(h,1<<j,work,gap);
                auto both=drop(g,mask|(1<<j),work,gap);
                LONG delta=0;
                if(twice.ids!=both.ids)throw std::runtime_error("membership");
                for(size_t i=0;i<twice.ids.size();i++)delta=std::max(delta,dist(twice.frames[i],both.frames[i]));
                row(p.id,"successive",n,key+char('A'+j),outcome(twice,work),delta,double(maxHit(twice.frames)),double(holes(twice.slots,work,gap)));
            }
        }
    }
}

void workspace(Profile p){
    const LONG gap=std::lround(kScreenAir*p.scale);
    RECT work{gap,gap,p.width-gap,p.height-p.bar-gap},full=work;full.bottom+=p.bar;
    for(int n=2;n<=6;n++)for(int style=0;style<4;style++){
        const Group g=makeGroup(n,style,work,gap);
        const auto key=to_string(style);
        row(p.id,"open",n,key,outcome(g,work),double(maxHit(g.frames)),double(holes(g.slots,work,gap)),g.tight);
        if(style==3)continue;
        closures(p,n,style,g,work,gap);
        if(g.tight||maxHit(g.frames))continue;
        Group next=g;
        LONG err=0;
        for(auto& slot:next.slots){
            const auto old=slot;
            slot=StageSlotIn(old,work,full,gap);
            err=std::max(err,dist(old,StageSlotIn(slot,full,work,gap)));
        }
        fit(next,full);
        check(p.id,"barReturn",n,key,err<=1 && outcome(next,full)=="ok",err);
        transition(p,"barOut",n,key,g.frames,next.frames,true);
        transition(p,"barIn",n,key,next.frames,g.frames,true,false,false);
        // A removal 100 ms into bar-out. TendTiles waits for settling, then closes up.
        for(int i=0;i<n;i++){
            const auto h=drop(next,1<<i,full,gap);
            const string sub=key+char('A'+i);
            Rects surviving;
            for(int j:h.ids)surviving.push_back(next.frames[j]);
            transition(p,"closeAfterBar",n,sub,surviving,h.frames);
            transition(p,"restoreGroup",n,sub,h.frames,surviving);
        }
        if(style!=0)continue;
        std::vector<SIZE> least(n,{240,160});
        for(int i=0;i<n;i++)for(int axis=0;axis<2;axis++){
            RECT slot=g.slots[i];
            if(axis?slot.bottom==work.bottom:slot.right==work.right)continue;
            for(int by:{-140,140,2000}){
                RECT to=slot;
                (axis?to.bottom:to.right)+=by;
                const auto moved=StageResize(g.slots,i,slot,to,least,gap);
                const string label=to_string(i)+"_"+to_string(axis)+"_"+to_string(by);
                bool ok=true;
                for(auto r:moved)ok&=inside(work,r)&&width(r)>=240&&height(r)>=160;
                check(p.id,"resize",n,label,ok&&!maxHit(moved),double(maxHit(moved)),double(holes(moved,work,gap)),dist(slot,moved[i]));
            }
        }
    }
    // A linked resize model. The two sides of the divider can have different update rates.
    Rects pair={{work.left,work.top,p.width/2-gap/2,work.bottom},{p.width/2+gap/2,work.top,work.right,work.bottom}};
    std::vector<SIZE> minimum(2,{250,200});
    RECT wider=pair[0];wider.right+=240;
    const auto changed=StageResize(pair,0,pair[0],wider,minimum,gap);
    for(bool slow:{false,true}){
        StageElastic elastic; double t=0,dt=1000./p.hz; LONG largest=0,smallest=gap;double when=0;
        for(int j=1;j*dt<900;j++){
            t+=slow?elastic.Step(dt,j*dt>=260):dt;
            auto left=StageWayAt({pair[0],changed[0]}, {},float(t/kSlideMs));
            auto right=StageWayAt({pair[1],changed[1]}, {},float(j*dt/kSlideMs));
            const LONG room=right.left-left.right;
            if(room>largest){largest=room;when=j*dt;}
            smallest=std::min(smallest,room);
        }
        row(p.id,"splitDelay",2,slow?"slow":"sync",largest>gap+1?"gap":"ok",gap,largest,when,smallest);
    }
    // Ground excludes maximized / transient windows. Check drop sizing and hit masks independently.
    auto restored=StageDropRect({p.width,p.height},true,float(p.width)/p.height,mid(work),work);
    check(p.id,"max",2,"drop",inside(work,restored)&&width(restored)<width(work),width(restored),height(restored));
    Rects overlay{work,restored};
    check(p.id,"max",2,"dialog",!StageOpenDesktop(mid(restored),{},overlay,gap),double(overlap(work,restored)));
    check(p.id,"desktop",2,"divider",!StageOpenDesktop(mid(work),{},pair,gap));
}
StageKeys keys(const StageKeys& stage,const Cards& cards){
    auto out=stage;for(const auto& c:cards)out.insert(out.end(),c.begin(),c.end());
    std::ranges::sort(out);return out;
}
void cards(){
    const std::wstring a=L"edit|1",b=L"edit|2",c=L"web|3",d=L"chat|4",e=L"mail|5";
    StageKeys stage{a,c};Cards recent{{b,d},{e}};
    const auto all=keys(stage,recent);
    for(int i=0;i<6;i++){
        auto to=recent.front(),prev=stage;
        StageApplyReplacedGroups(recent,stage,to,prev,{});
        check('X',"cards",5,"swap"+to_string(i),stage==to && recent.front()==prev && keys(stage,recent)==all);
    }
    bool merged=StageMergeGroups(stage,recent,{},a,{b,d});
    check('X',"cards",5,"merge",merged&&stage==StageKeys{b,d,a}&&recent.front()==StageKeys{c}&&keys(stage,recent)==all);
    const auto before=stage;
    check('X',"cards",5,"excluded",!StageMergeGroups(stage,recent,{L"chat"},d,{e})&&stage==before&&keys(stage,recent)==all);
    Cards mixed{{a,b,c},{d},{e}};
    StageSplitSameApps(mixed);
    check('X',"cards",5,"splitSame",mixed==Cards{{a,c},{b},{d},{e}}&&keys({},mixed)==all);
    auto folded=StageFoldApps({{a},{c,d},{b},{e}});
    check('X',"cards",5,"fold",folded==Cards{{a,b},{c,d},{e}}&&keys({},folded)==all);
    for(auto gone:all){
        auto local=mixed;
        for(auto& g:local)std::erase(g,gone);
        std::erase_if(local,[](const auto& g){return g.empty();});
        auto expected=all;std::erase(expected,gone);
        check('X',"cards",5,"close"+to_string(gone.back()-L'0'),keys({},StageFoldApps(local))==expected);
    }
    auto moved=StageMoveKeys(mixed,{a},{e});
    check('X',"cards",5,"move",moved&&keys({},mixed)==all&&StageSameCard(mixed,{a,e})>=0);
    check('X',"cards",5,"pluck",StageMoveKeys(mixed,{a},{})&&keys({},mixed)==all);
    check('X',"cards",5,"targetGone",!StageMoveKeys(mixed,{a},{L"gone|9"})&&keys({},mixed)==all);
    check('X',"cards",5,"sourceGone",!StageMoveKeys(mixed,{L"gone|9"},{d})&&keys({},mixed)==all);
    // Compare the lead group with the whole folded card, which spans two storage groups.
    Cards separate{{a},{b},{c,d}};
    auto expected=keys({},separate);
    auto display=StageFoldApps(separate);
    auto lead=separate;
    bool ok=StageMoveKeys(lead,{a},{c});
    check('X',"cards",4,"lead",ok&&keys({},lead)==expected);
    StageMoveKeys(separate,display.front(),{c});
    check('X',"boundary",4,"foldedKeyList",keys({},separate)==expected,double(keys({},separate).size()));
    Cards partial{{a,c},{d}};
    expected=keys({},partial);
    StageMoveKeys(partial,{a,b},{d});
    check('X',"boundary",3,"closedDuringDrag",keys({},partial)==expected,double(keys({},partial).size()));
    StageKeys active{c}; Cards other{{a,b}};
    expected=keys(active,other);
    StageMergeGroups(active,other,{},d,{a});
    check('X',"boundary",3,"staleMerge",keys(active,other)==expected,double(keys(active,other).size()));
}
void attention(){
    StageDesktopStowState st;
    auto step=[&](int at,bool pressed,LONG x,bool settling,bool pointer){
        return StepStageDesktopStow(st,true,pressed,{x,400},4,4,at,100,settling,pointer);
    };
    HoldStageDesktopStow(st);
    bool a=step(1,false,10,true,false),b=step(250,false,10,false,false);
    check('X',"focus",3,"transientDesktop",!a&&!b);
    step(300,true,10,false,true);step(340,true,45,false,true);step(350,false,45,false,true);
    check('X',"focus",3,"drag",!step(550,false,45,false,true));
    step(600,true,45,false,true);step(620,false,45,false,true);
    bool fire=step(720,false,45,false,true);
    check('X',"focus",3,"clickOnce",fire&&!step(820,false,45,false,true));
    EdgeDockKeys k{}; k.gone=true;
    check('X',"focus",3,"closed",EdgeDockPassed(k));
    k.switcher=true; check('X',"focus",3,"altTab",!EdgeDockPassed(k));
    k.switcher=false;k.ownDialog=true;check('X',"focus",3,"dialog",!EdgeDockPassed(k));
    EdgeDockStay stay;stay.Step(false,true,1);
    check('X',"focus",3,"leave",stay.Step(false,false,10)&&stay.Step(false,false,359)&&!stay.Step(false,false,360));
    check('X',"focus",3,"hidden",!EdgeDockGone(true,false,100,499)&&EdgeDockGone(true,false,100,500)
        &&!EdgeDockGone(true,true,100,501)&&EdgeDockGone(false,false,0,1));
}

void dock(Profile p){
    const RECT screen{0,0,p.width,p.height},free{0,0,p.width,p.height-p.bar};
    for(bool right:{p.right,!p.right}){
        const string side=right?"R":"L";
        const RECT neighbour=right?RECT{p.width,0,p.width+1920,1080}:RECT{-1920,0,0,1080};
        const Rects dual{screen,neighbour},single{screen};
        for(int n:{2,3,4,5,6,8,10,12,16}){
            const string type=n<=6?"tabs":"tabStress";
            Rects shown,hidden;
            int unreachable=0;
            LONG leastClicks=p.height;
            for(int i=0;i<n;i++){
                RECT was{80,60,480+100*(i%5),650};
                const auto size=EdgeDockFirstSize(was,free,p.scale);
                const auto out=EdgeDockOut(size,free,right,p.scale,true);
                const auto away=EdgeDockOutside(out,screen,single,right,p.scale);
                const auto across=EdgeDockOutside(out,screen,dual,right,p.scale);
                const auto tabs=EdgeDockTabsAt(out,free,n,right,p.scale);
                if(!inside(free,out)||!inside(free,tabs)||overlap(tabs,out)||!away.slide||across.slide||
                    overlap(away.frame,screen)||overlap(across.frame,screen)||overlap(across.frame,neighbour))
                    throw std::runtime_error("dock geometry");
                shown.push_back(out);hidden.push_back(away.frame);
                if(i==0){
                    std::vector<LONG> hits(n);
                    for(LONG y=0;y<height(tabs);++y){
                        int slot=EdgeDockTabAt(y,n,p.scale);
                        if(slot>=0)hits.at(slot)++;
                    }
                    unreachable=int(std::ranges::count(hits,0L));
                    leastClicks=std::ranges::min(hits);
                }
                auto freed=EdgeDockFreed(out,{width(was),height(was)},free);
                if(!inside(free,freed)||width(freed)!=width(was)||height(freed)!=height(was))throw std::runtime_error("undock");
            }
            int current=0;std::set<int> seen;
            for(int i=0;i<n;i++){seen.insert(current); current=EdgeDockNext(current,n,true);}
            if(current!=0||int(seen.size())!=n||EdgeDockNext(0,n,false)!=n-1)throw std::runtime_error("wheel");
            row(p.id,type,n,side,unreachable?"clipped":"ok",unreachable,leastClicks,double(seen.size()),height(free));
            if(n>6)continue;
            for(int i=0;i<n;i++){
                int next=EdgeDockNext(i,n,true);
                string name=side+to_string(i);
                const auto docked=shown[i];
                auto target=EdgeDockDragged({right?p.width-1:1,150},docked,screen,free,right,false,p.scale);
                if(target!=EdgeDockPull::In)throw std::runtime_error("drag edge");
                const double dt=1000./p.hz;
                LONG jump=0; RECT last=hidden[next]; int both=0,neither=0;
                for(int frame=1;frame*dt<kInMs+2*dt;frame++){
                    const double t=frame*dt;
                    const auto old=DockSlideAt(shown[i],hidden[i],float(t/kAwayMs),false);
                    const auto now=DockSlideAt(hidden[next],shown[next],float(t/kInMs),true);
                    bool on=overlap(screen,old)>0,other=overlap(screen,now)>0;
                    both+=int(on&&other);neither+=int(!on&&!other);
                    jump=std::max(jump,dist(last,now));last=now;
                }
                check(p.id,"dockSwitch",n,name,neither==0&&!dist(last,shown[next]),jump,both,neither);
                const auto reverse=DockSlideAt(hidden[i],shown[i],float(100/kInMs),true);
                check(p.id,"dockReverse",n,name,!dist(reverse,DockSlideAt(reverse,hidden[i],0,false))&&
                     !dist(hidden[i],DockSlideAt(reverse,hidden[i],1,false)));
                const double duration=DockLeaveMs(free,docked,hidden[i]);
                RECT first=DockLeaveAt(free,docked,hidden[i],0,duration).at,end=DockLeaveAt(free,docked,hidden[i],duration,duration).at;
                check(p.id,"dockMax",n,name,!dist(first,free)&&!dist(end,hidden[i]),duration,dist(first,free),dist(end,hidden[i]));
                const auto before=EdgeDockTabsAt(shown[i],free,n,right,p.scale),to=EdgeDockTabsAt(shown[next],free,n,right,p.scale);
                RECT tab=before;LONG biggest=0;int unsafe=0;
                for(int step=0;step<40&&dist(tab,to);++step){
                    RECT r=EdgeDockTabsStep(tab,to,shown[next]);biggest=std::max(biggest,dist(tab,r));
                    unsafe+=int(overlap(r,shown[next])>0);tab=r;
                }
                check(p.id,"tabStep",n,name,!unsafe&&!dist(tab,to),biggest,dist(before,to));
                for(int closed=0;closed<n;closed++){
                    std::vector<EdgeDockTurn> turns;
                    int wanted=-1;unsigned long long best=0;
                    for(int j=0;j<n;j++)if(j!=closed){
                        auto used=100u+unsigned((j-i+n-1)%n);
                        if(j==i|| (closed==i&&used>best)){wanted=int(turns.size());best=used;}
                        turns.push_back({j==i,used});
                    }
                    auto pick=EdgeDockLatest(turns);
                    check(p.id,closed==i?"closeActive":"closeHidden",n,name+"_"+to_string(closed),pick==wanted,pick,wanted);
                }
            }
        }
        check(p.id,"edge",2,side+"corner",!EdgeDockCalls(1,free,p.scale)&&EdgeDockCalls(200,free,p.scale));
        EdgeDockCall call;
        bool first=call.Step(1,true,100,10),held=call.Step(1,false,100,999);
        call.Step(-1,false,100,1001);call.Step(1,false,100,1010);
        check(p.id,"edge",2,side+"press",!first&&!held&&call.Step(1,false,100,1110));
    }
}

// Explicit three-column fixture, independent of automatic sorting. Each missing
// window is removed from the live set. The joining pane is a separate flight.
void interrupted(Profile p){
    const LONG gap=std::lround(kScreenAir*p.scale);
    const RECT window{gap,gap,p.width-gap,p.height-p.bar-gap};
    RECT large=window; large.bottom+=p.bar;
    Group base;
    for(int i=0;i<3;i++){
        LONG x=window.left+(width(window)+gap)*i/3;
        LONG end=window.left+(width(window)+gap)*(i+1)/3-gap;
        base.slots.push_back({x,window.top,end,window.bottom});
        base.ids.push_back(i); base.tiles.push_back({{700,500},{220,160}});
    }
    fit(base,window);
    for(int k=0;k<3;k++){
        // Each trace starts afresh. With a change of membership during settling
        // the surviving windows first finish the bar movement, then TendTiles runs.
        double dt=1000./p.hz;int event=int(std::lround(100/dt));
        Group state=base;
        for(auto& slot:state.slots)slot=StageSlotIn(slot,window,large,gap);
        fit(state,large);
        double when=0;LONG peak=0;int unsafe=0;Rects prev=base.frames;
        for(int frame=1; ;frame++){
            double t=std::min(1.,frame*dt/motion::kBarOutMs);
            Rects now;
            for(int j=0;j<3;j++){
                if(frame>=event && j==k)continue;
                RECT r=StageRectAt(base.frames[j],state.frames[j],motion::BarSlide(float(t)));
                peak=std::max(peak,dist(prev[j],r));prev[j]=r;now.push_back(r);
            }
            unsafe+=int(maxHit(now)>0);
            if(t>=1){when=frame*dt;break;}
        }
        const auto next=drop(state,1<<k,large,gap);
        Rects from;
        for(int id:next.ids)from.push_back(prev[id]);
        auto flow=animate(from,next.frames,p.hz,false,false,false,false,false);
        const string pos=string(1,char('A'+k));
        check(p.id,"midClose",3,pos,next.plan=="local"&&!unsafe&&!flow.hit&&next.ids.size()==2,
              event*dt,when-event*dt,peak,flow.jump);
        // Minimize and restore, parked membership and the return to saved slots.
        StageKeys active{L"x|1",L"y|2",L"z|3"},orig=active;
        StageKeys remainder=active;
        remainder.erase(remainder.begin()+k);
        Cards stack;
        StageApplyReplacedGroups(stack,active,remainder,{orig[k]},{});
        bool down=active==remainder&&stack==Cards{{orig[k]}};
        StageApplyReplacedGroups(stack,active,orig,{},{});
        check(p.id,"minRestore",3,pos,down&&stack.empty()&&active==orig);
        // A joined pane is now docked with another app. Docked panes are overlays.
        auto side=EdgeDockOut(EdgeDockFirstSize(state.frames[k],large,p.scale),large,p.right,p.scale,true);
        auto tabs=EdgeDockTabsAt(side,large,2,p.right,p.scale);
        const auto freed=EdgeDockFreed(side,{width(state.frames[k]),height(state.frames[k])},large);
        check(p.id,"joinDock",3,pos,inside(large,side)&&inside(large,tabs)&&!overlap(tabs,side)
            &&inside(large,freed)&&width(freed)==width(state.frames[k])&&height(freed)==height(state.frames[k])
            &&!maxHit(next.frames),double(overlap(side,next.frames[0])+overlap(side,next.frames[1])));
        // Maximize one then close it. Model the pre-existing remaining slots, not the overlaid frame.
        auto zoomed=state.frames;zoomed[k]=large;
        check(p.id,"maxClose",3,pos,StageOverlap(zoomed)&&outcome(next,large)=="ok"&&!maxHit(next.frames));
    }
    // A caller first raises another tab, then redirects the same slide after 100 ms.
    for(bool right:{false,true}){
        Rects monitors{{0,0,p.width,p.height}};
        RECT target=EdgeDockOut({580,550,30},window,right,p.scale,true);
        auto away=EdgeDockOutside(target,monitors[0],monitors,right,p.scale).frame;
        RECT at=away;LONG jump=0;double dt=1000./p.hz;
        for(int j=0;j<4;j++){
            const auto start=at,end=j%2?away:target;
            double ms=j%2?kAwayMs:kInMs;
            if(dist(at,DockSlideAt(start,end,0,j%2==0)))throw std::runtime_error("reverse discontinuity");
            for(int i=1;i*dt<=(j==3?ms+dt:100.00001);i++){
                auto r=DockSlideAt(start,end,float(i*dt/ms),j%2==0);
                jump=std::max(jump,dist(r,at)); at=r;
            }
        }
        check(p.id,"dockRapid",3,right?"R":"L",!dist(at,away),jump);
    }
}

// Targeted A/B on the same pair of remaining windows. Keep the 340 ms
// endpoint. The control only changes the phase of one axis in pure translations.
void axisTest(Profile p){
    const LONG gap=std::lround(kScreenAir*p.scale);
    RECT work{gap,gap,p.width-gap,p.height-p.bar-gap};
    const auto g=makeGroup(3,2,work,gap),h=drop(g,1,work,gap);
    Rects a{g.frames[1],g.frames[2]},b=h.frames;
    for(int k=0;k<2;k++)
        if(width(a[k])!=width(b[k])||height(a[k])!=height(b[k])){row(p.id,"axis",3,"mixed","skip",width(a[k]),width(b[k]),height(a[k]),height(b[k]));return;}
    for(int mode=0;mode<3;mode++){
        const double dt=1000./p.hz;
        const string name=mode==0?"base":mode==1?"xFirst":"yFirst";
        long long hit=0;int crossed=0; LONG jump=0;
        Rects prev=a;
        for(int i=0;;i++){
            const float t=float(std::min(1.,i*dt/kGlideMs));
            const float later=t-.8f*t*(1-t);
            Rects now;
            for(int j=0;j<2;j++){
                RECT x=StageRectAt(a[j],b[j],StageSlideEase(mode==2?later:t));
                RECT y=StageRectAt(a[j],b[j],StageSlideEase(mode==1?later:t));
                RECT r{x.left,y.top,x.right,y.bottom};
                jump=std::max(jump,dist(prev[j],r));now.push_back(r);
                if(t==1&&dist(b[j],r))throw std::runtime_error("axis endpoint");
            }
            const auto peak=maxHit(now);
            hit=std::max(hit,peak);crossed+=int(peak>0);
            if(p.id=='A'){
                trace<<name<<","<<i*dt;
                for(auto r:now)trace<<","<<r.left<<","<<r.top<<","<<r.right<<","<<r.bottom;
                trace<<","<<peak<<"\n";
            }
            prev=now;
            if(t==1)break;
        }
        row(p.id,"axis",3,name,hit?"cross":"ok",double(hit),crossed,jump,kGlideMs);
    }
}
void flightTest(Profile p){
    // Isolate start offsets and flight curves. No OS involvement or fading.
    for(int n=2;n<=6;n++)for(int variant=0;variant<4;variant++){
        double dt=1000./p.hz;
        const bool returning=variant!=0;
        const double ms=returning?kStageInMs:kStageOutMs;
        double first=1e6,last=0,peak=0; int done=0;
        for(int k=0;k<n;k++){
            double shift=kStageStaggerMs*std::min(k,kStageStaggerMost);
            double prev=returning?0:1,base=0;
            bool reversed=false;
            for(int i=0;i<300;i++){
                double now=i*dt;
                if(variant==3&&now>=100 && k==0)break;
                if(variant==2&&now>=150 && !reversed){base=prev;shift=now;reversed=true;}
                double pos=0;
                if(reversed)pos=base*(1-StageFlightStep(float((now-shift)/kStageOutMs),true).x);
                else {
                    auto step=StageFlightStep(float((now-shift)/ms),!returning);
                    pos=returning?step.x:1-step.x;
                }
                if(pos<-.00001||pos>1.00001)throw std::runtime_error("flight range");
                peak=std::max(peak,std::abs(pos-prev)*1000);
                prev=pos;
                if((variant!=2||reversed)&&std::abs(pos-(variant==1||variant==3?1.:0.))<1e-8){
                    first=std::min(first,now);last=std::max(last,now);++done;break;
                }
            }
        }
        const char* labels[]={"park","restore","cancel","closeFirst"};
        check(p.id,"flight",n,labels[variant],done==n-int(variant==3),first,last,peak,done);
    }
}
int run(){
    for(auto p:profiles){workspace(p);dock(p);interrupted(p);axisTest(p);flightTest(p);}
    cards();attention();return 0;
}

int main(){try{return run();}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 2;}}
