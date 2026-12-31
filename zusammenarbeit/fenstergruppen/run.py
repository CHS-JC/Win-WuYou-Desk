"""x64 Developer PowerShell, from the repository root: py zusammenarbeit/fenstergruppen/run.py ../gruppen-labor"""
from pathlib import Path
import csv, subprocess as sp, sys, collections
src=Path(__file__).resolve().parent
repo=src.parents[1]
output=Path(sys.argv[1]).resolve()
output.mkdir(parents=True,exist_ok=True)
def source(rev,name):
    return sp.check_output(['git','show',rev+':native/core/'+name],cwd=repo).decode('utf8')
def between(s,left,right):
    return s[s.index(left):s.index(right,s.index(left))]
def build(rev):
    folder=output/rev
    (folder/'ui').mkdir(parents=True,exist_ok=True)
    for name in ['motion.h','stage_excluded.h']+['ui/'+x+'.h' for x in
       'stage_arrange stage_live stage_motion stage_way stage_merge stage_sets stage_watch edge_dock_rules dock_slide'.split()]:
        (folder/name).write_text(source(rev,name),encoding='utf8')
    dock=source(rev,'ui/dock_slide.cpp')
    edge=source(rev,'ui/edge_dock.cpp')
    slide=source(rev,'ui/stage_slide.cpp')
    tiles=source(rev,'ui/stage_tiles.cpp')
    air=source(rev,'shell/screen_air.h')
    code='namespace wuyou {\n'+between(dock,'constexpr double kLeaveMs','constexpr DWORD kNoFrameMs')
    for s,k in [(edge,'kInMs'),(slide,'kSlideMs'),(air,'kScreenAir'),(slide,'kSlidePx'),(tiles,'kGlideMs')]:
        code+=next(x for x in s.splitlines() if 'constexpr ' in x and ' '+k+' =' in x)+'\n'
    code+=between(dock,'float DockSlideEase(', 'struct DockSlide::Job')+'\n}\n'
    (folder/'dock.inc').write_text(code,encoding='utf8')
    (folder/'test.cpp').write_text((src/'test.cpp').read_text('utf-8-sig'),encoding='utf8')
    sp.run(['cl','/nologo','/std:c++20','/EHsc','/utf-8','/O2','/W4','/WX','/I.','test.cpp','user32.lib','/Fe:test.exe'],cwd=folder,check=True)
    result=list(csv.reader(sp.check_output([str(folder/'test.exe')],cwd=folder,text=True).splitlines()))
    return result,(folder/'trace.csv').read_bytes()
def save(name,header,rows):
    with (output/name).open('w',newline='',encoding='utf8') as f:
        w=csv.writer(f,lineterminator='\n')
        w.writerow(header.split(','))
        w.writerows(rows)
a,trace=build('9de6a21')
b,trace2=build('820c14a')
assert a==b and a and trace==trace2
(output/'trace.csv').write_bytes(trace)
assert all(len(row)==9 for row in a)
assert len({tuple(row[:4]) for row in a})==len(a)
print('Both revisions identical, cases:',len(a))
save('cases.csv','profil,typ,n,fall,ergebnis,a,b,c,d',a)
totals=collections.Counter((row[1],row[4]) for row in a)
save('counts.csv','typ,ergebnis,anzahl',[[*key,n] for key,n in sorted(totals.items())])
for k,n in sorted(totals.items()):print(*k,n)
