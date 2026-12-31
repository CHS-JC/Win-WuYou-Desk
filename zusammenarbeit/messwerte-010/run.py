"""x64 MSVC developer prompt: py zusammenarbeit/messwerte-010/run.py ../vergleich010"""
from pathlib import Path
import csv
import subprocess as sp
import sys

here=Path(__file__).resolve().parent
repo=here.parents[1]
out=Path(sys.argv[1]).resolve()
out.mkdir(parents=True,exist_ok=True)
rev='ea1bdda'
def source(name):
    return sp.check_output(['git','show',rev+':native/core/'+name],cwd=repo)
def table(file):
    with file.open(encoding='utf-8-sig',newline='') as f:
        return list(csv.reader(f))

# Exercise the original bounded waits, without a running instance or real shell calls.
(out/'shell').mkdir(exist_ok=True)
for path in ['shell/patient_call.cpp','shell/patient_call.h','clock.h','log.h']:
    (out/path).write_bytes(source(path))
sp.run(['cl','/nologo','/std:c++20','/EHsc','/utf-8','/O2','/W4','/WX','/DNOMINMAX',
        '/DUNICODE','/D_UNICODE','/I.',str(here/'wait.cpp'),'shell/patient_call.cpp',
        'user32.lib','/Fe:wait.exe'],cwd=out,check=True)
with (out/'wait.csv').open('wb') as f:
    sp.run([str(out/'wait.exe')],cwd=out,stdout=f,timeout=25,check=True)
times=table(out/'wait.csv')
assert len(times)==3
for target,limit,elapsed,refused,independent,again,count in times[1:]:
    assert int(limit)<=float(elapsed)<int(limit)+1000 and int(count)==1011
    assert float(refused)<200 and float(independent)<1000

# Reuse the isolated motion generator from 009. No counterfactual applied to 3.4.9.
old=here.parent/'messwerte-009'
script=(old/'run.py').read_text('utf-8-sig').split('def group(')[0]
script=script.replace('root=Path(__file__).resolve().parents[2]','root=Path(sys.argv[2])')
script=script.replace("if ver=='348':","if ver in ('348','349'):")
script=script.replace('"if version==\'348\'"', '"if version in (\'348\',\'349\')"')
script+="\nsingle('348','37afe53')\nsingle('349','ea1bdda')\n"
(out/'motion.py').write_text(script,'utf8')
sp.run([sys.executable,str(out/'motion.py'),str(out),str(repo)],check=True,cwd=out)
a=table(out/'348/simulation-008/fluss.csv')
b=table(out/'349/simulation-008/fluss.csv')
assert len(a)==len(b)==63 and a==table(old/'fluss.csv')
assert [r[:4] for r in a]==[r[:4] for r in b]
assert b==table(old/'fluss-kontrolle.csv')
with (out/'wechsel.csv').open('w',newline='',encoding='utf8') as f:
    w=csv.writer(f,lineterminator='\n')
    w.writerow(b[0][:4]+['wechsel348_px','wechsel349_px','vor349_px','nach349_px','ziel_fehler349_px'])
    for p,q in zip(a[1:],b[1:]):
        assert float(q[7])==float(q[8])==0
        if p[2] in ('reverse','retarget'):
            w.writerow(p[:4]+[p[7],q[7],q[11],q[12],q[8]])
assert len(table(out/'wechsel.csv'))==19
print('62 motion rows verified, 18 changes of direction or target, all identical to the control in 009.')
