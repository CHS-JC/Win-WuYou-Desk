"""Run from an x64 MSVC developer prompt. Only the local Git objects and synthetic input are used."""
from pathlib import Path
import subprocess as sp
import sys, csv, itertools
src=Path(__file__).resolve().parent
repo=src.parents[1]
out=Path(sys.argv[1]).resolve()
out.mkdir(parents=True,exist_ok=True)
def source(rev,file):
    return sp.check_output(['git','show',rev+':native/core/'+file],cwd=repo).decode('utf8')
def between(s,start,end):
    return s[s.index(start):s.index(end,s.index(start))].strip()
def function(s,name):
    first=s[s.index(name):].splitlines()[0]
    if first.endswith('}'): return first
    return between(s,name,'\n}')+'\n}'
def const(s,name):
    return next(x for x in s.splitlines() if x.startswith("constexpr ") and (' '+name+' =') in x)
def build(rev,version):
    base=out/version
    (base/'ui').mkdir(parents=True,exist_ok=True)
    for f in ['motion.h','ui/stage_live.h','ui/stage_way.h','ui/stage_motion.h','ui/stage_empty.h','ui/stage_arrange.h']:
        (base/f).write_text(source(rev,f),encoding='utf8')
    follow=source(rev,'ui/stage_follow.cpp')
    slide=source(rev,'ui/stage_slide.cpp')
    code=(src/'labor.cpp.in').read_text(encoding='utf-8-sig')
    block='\n'.join(const(follow,k) for k in ['kInMs','kWholeLateMs','kGapLateMs','kProvesMs','kProved','kLookAgainMs','kBlankMs'])
    block+='\n'+'\n'.join(const(slide,k) for k in ['kNewWayPart','kSlideMs','kCatchUp','kStallMs','kUnseenMostMs'])
    block+='\n'+function(follow,'bool Near(SIZE')
    block+='\n'+function(slide,'SIZE SizeOf(')
    block+='\n'+between(follow, 'SIZE StageManager::DrawnOf' if version=='347' else 'void StageManager::ShowLive','// One frame of it.')
    block+='\n'+function(slide,'void StageManager::TurnTo')
    block+='\n'+function(slide,'double StageManager::SeenStep')
    block+='\n'+next(x.strip().replace('static constexpr motion::Spring','constexpr motion::Spring') for x in source(rev,'ui/start_menu.h').splitlines() if ' kFolderClose{' in x)
    code=code.replace('/*SOURCE*/',block)
    code=code.replace('/*REQUALIFY*/',between(follow,'const bool whole = l.frame.bitmap','step = paced();'))
    (base/'lab.cpp').write_text(code,encoding='utf8')
    sp.run(['cl','/nologo','/std:c++20','/EHsc','/utf-8','/O2','/W4','/WX','/I.','lab.cpp','user32.lib','/Fe:lab.exe'],cwd=base,check=True)
    return sp.check_output([str(base/'lab.exe')],cwd=base,text=True).splitlines()
def save(name,header,rows):
    with (out/name).open('w',newline='',encoding='utf8') as f:
        csv.writer(f,lineterminator='\n').writerows([header.split(',')]+rows)
versions={'346':'9de6a21','347':'820c14a'}
shots=[]
motion=[]
limits=[]
for version,rev in versions.items():
    data=list(csv.reader(build(rev,version)))
    frames=[r[1:] for r in data if r[0]=='P']
    assert len({tuple(r[:5]) for r in frames})==len(frames)==4*2*4*9
    assert all(r[-1]=='1' for r in frames)
    assert all(r[-2]=='1' for r in frames if r[4]=='ok')
    shots.extend([[version]+r for r in frames])
    paths=[r[1:] for r in data if r[0]=='M']
    assert paths and (not motion or paths==motion)
    motion=paths
    assert len(paths)==62 and all(float(x[7])==0 and float(x[8])==0 and float(x[9])==0 for x in paths)
    new_limits=[r[1:] for r in data if r[0]=='T']
    assert len(new_limits)==4 and (not limits or new_limits==limits)
    limits=new_limits
for pair in itertools.combinations([0,1,2],2):
    assert len({tuple(row[i] for i in pair) for row in ['001','010','100','111']})==4
save('grenzen.csv','hoehe_px,schwarzer_rand_px,zeilen,luecke',limits)
save('bilder.csv','version,fall,hz,richtung,phase,probe,foot,edges,uebernommen,folge_ok',shots)
save('fluss.csv','fall,hz,weg,last,dauer_ms,still_ms,schritt_px,wechsel_px,ziel_fehler_px,gegenbewegung_px,feder_ueber_px,vor_wechsel_px,nach_wechsel_px',motion)
print('Verified',len(shots),'image cases total and',len(motion),'motion cases identical between versions')
