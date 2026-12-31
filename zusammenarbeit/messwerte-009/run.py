"""x64 MSVC developer prompt. py zusammenarbeit/messwerte-009/run.py ../vergleich009"""
from pathlib import Path
import csv, subprocess as sp, sys

root=Path(__file__).resolve().parents[2]
dest=Path(sys.argv[1]).resolve()
dest.mkdir(exist_ok=True,parents=True)
def read(folder,name):
    return (root/'zusammenarbeit'/folder/name).read_text('utf-8-sig')
def edit(s,a,b):
    if s.count(a)!=1: raise ValueError(a)
    return s.replace(a,b)
def run(folder,version,py,name,cpp):
    target=dest/version/folder
    target.mkdir(exist_ok=True,parents=True)
    py=edit(py,'repo=src.parents[1]','repo=Path(sys.argv[2])')
    (target/'run.py').write_text(py,'utf8')
    (target/name).write_text(cpp,'utf8')
    sp.run([sys.executable,str(target/'run.py'),str(target),str(root)],check=True)
    return target
def table(path):
    with path.open(encoding='utf-8-sig') as f:return list(csv.reader(f))
def single(ver,rev,control=False):
    folder='simulation-008'
    py=read(folder,'run.py')
    cpp=read(folder,'labor.cpp.in')
    py=edit(py,"versions={'346':'9de6a21','347':'820c14a'}",f"versions={{'{ver}':'{rev}'}}")
    py=edit(py,'motion cases identical between versions','motion cases for '+ver)
    if ver=='348':
        py=edit(py,"'kGapLateMs','kProvesMs','kProved','kLookAgainMs',","")
        py=edit(py,"if version=='347'","if version=='348'")
        py=edit(py,"    block+='\\n'+function(slide,'void StageManager::TurnTo')",
                """    block+='\\n'+function(slide,'StageCarry StageManager::CarryOf')
    block+='\\n'+function(slide,'void StageManager::TurnTo')""")
        py=edit(py,'float(x[7])==0 and float(x[8])==0 and float(x[9])==0','float(x[8])==0')
        cpp=edit(cpp,'int frames=0,proved=5;', 'int frames=0;')
        cpp=edit(cpp,'    if(phase==3)l.proved=0; // reset by StepLive when Land starts','')
        cpp=edit(cpp,'    StageWay way;', '''    StageWay way;
    bool moving=true,by=false;
    StageCarry carry;''')
        cpp=edit(cpp,'    RECT SlideRect(const Slide& s) const {','''    StageCarry CarryOf(const Slide&,const RECT&) const;
    RECT SlideRect(const Slide& s,double ahead=0) const {
        const double at=s.elapsed+ahead;''')
        cpp=edit(cpp,'std::clamp(s.elapsed/s.ms','std::clamp(at/s.ms')
        cpp=edit(cpp,'return s.bar ? StageRectAt','return s.carry.On(s.bar ? StageRectAt')
        cpp=edit(cpp,'s.way,t);','s.way,t),at);')
        cpp=edit(cpp,'StageLines::At(22,h)','StageLines::At(StageLines::kLines-2,h)')
    if control:
        original='    s.carry = CarryOf(s, to);\n    s.from = SlideRect(s);'
        correction='    const RECT here = SlideRect(s);\n    s.carry = CarryOf(s, to);\n    s.from = here;'
        py=edit(py,"    code=code.replace('/*SOURCE*/',block)",
                f"    assert block.count({original!r})==1\n    block=block.replace({original!r},{correction!r})\n    code=code.replace('/*SOURCE*/',block)")
    return run(folder,'control' if control else ver,py,'labor.cpp.in',cpp)
def group(ver,rev,control=False):
    folder='fenstergruppen'
    py=read(folder,'run.py')
    cpp=read(folder,'test.cpp')
    py=py[:py.index('a,trace=build(')]+f"a,trace=build('{rev}')\n"+py[py.index("(output/'trace.csv')"):]
    py=edit(py,"'Both revisions identical, cases:'",repr(ver+' cases:'))
    if ver=='348':
        cpp=edit(cpp,'EdgeDockTabAt(y,n,p.scale)','EdgeDockTabAt(y,n,height(tabs),p.scale)')
        cpp=edit(cpp,'const auto way=bar?StageWay{}:StageWayOf(all);','''auto way=bar?StageWay{}:StageWayOf(all);
    if(!bar&&!way.two)way.ahead=StageApart(all);''')
    if control:
        cpp=edit(cpp,'    const double ms=bar?', '''    StageWay glide;
    std::vector<StageFromTo> paths;
    for(size_t i=0;i<to.size();i++)if(!slide(i)&&dist(from[i],to[i]))paths.push_back({from[i],to[i]});
    glide.ahead=StageApart(paths);
    const double ms=bar?''')
        cpp=edit(cpp,'linked||!slide(i)?StageWay{}:way','linked?StageWay{}:slide(i)?way:glide')
    return run(folder,'control' if control else ver,py,'test.cpp',cpp)
def check(path,ref,versioned=False):
    a=table(path)
    b=table(ref)
    if versioned:b=[b[0]]+[x for x in b[1:] if x[0]=='347']
    assert a==b,path
for ver,rev in [('347','820c14a'),('348','37afe53')]:
    one=single(ver,rev)
    many=group(ver,rev)
    if ver=='347':
        for name in ['bilder.csv','fluss.csv','grenzen.csv']:
            check(one/name,root/'zusammenarbeit'/one.name/name,name=='bilder.csv')
        for name in ['cases.csv','counts.csv','trace.csv']:
            check(many/name,root/'zusammenarbeit'/many.name/name)
        old=many
baseline=table(old/'cases.csv')
current=table(many/'cases.csv')
assert [x[:4] for x in baseline]==[x[:4] for x in current]
with (dest/'changes.csv').open('w',newline='',encoding='utf8') as f:
    w=csv.writer(f,lineterminator='\n')
    w.writerow(baseline[0][:4]+[x+'_'+v for v in ['347','348'] for x in baseline[0][4:]])
    for a,b in zip(baseline,current):
        if a!=b:w.writerow(a+b[4:])
print('Verified all six 3.4.7 tables against report 008.')

# Two isolated counterfactuals, separate from the revision results.
trial=single('348','37afe53',True)
assert table(trial/'bilder.csv')==table(one/'bilder.csv')
test=group('348','37afe53',True)
assert [x[:4] for x in table(test/'cases.csv')]==[x[:4] for x in current]
