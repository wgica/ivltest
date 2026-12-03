import { readFileSync } from 'node:fs';
const byTime=(a,b)=>a.datetime===b.datetime?((a.no||0)-(b.no||0)):(a.datetime<b.datetime?-1:1);
for (const key of ['2024-summer','2024-autumn','2025-summer','2025-autumn','2026-summer']) {
  const d = JSON.parse(readFileSync('data/ivl_' + key + '_matches.json','utf8'));
  const T=d.teams, N=T.length, idx=new Map(T.map((t,i)=>[t,i]));
  const all=d.matches.filter(m=>m.finished).sort(byTime);
  const st=T.map(()=>({wins:0,losses:0,nw:0,dc:0,mw:0,ml:0,md:0,played:0}));
  for(const m of all){ const ia=idx.get(m.teamA), ib=idx.get(m.teamB);
    let wa=0,wb=0,drew=0;
    for(const mp of m.maps){ if(mp.winner==='draw')drew++; else if(mp.winner==='A')wa++; else wb++; }
    const winA=m.winner===m.teamA, A=st[ia], B=st[ib];
    A.played++;B.played++;
    if(winA){A.wins++;B.losses++}else{B.wins++;A.losses++}
    A.mw+=wa;A.ml+=wb;B.mw+=wb;B.ml+=wa;A.md+=drew;B.md+=drew;
    A.nw+=wa-wb;B.nw-=wa-wb;A.dc+=winA?-drew:drew;B.dc-=winA?-drew:drew;
  }
  const key2=(i,j)=>{const a=st[i],b=st[j];return (b.wins-a.wins)||(b.nw-a.nw)||(b.dc-a.dc)||(b.mw-a.mw)||(i-j)};
  const order=[...Array(N).keys()].filter(i=>st[i].played>0).sort(key2);
  const offTeams=(d.standings||[]).filter(s=>s.official&&s.official.played>0).map(s=>s.team);
  const mine=order.map(i=>T[i]);
  const nmatch=mine.filter(t=>offTeams.includes(t)).length;
  let cmp='';
  // rank comparison on intersection
  const r1=new Map(mine.map((t,p)=>[t,p])), r2=new Map(offTeams.map((t,p)=>[t,p]));
  for(const t of mine){ if(r2.has(t)) cmp += (r1.get(t)===r2.get(t)?'=':'X'); }
  console.log('== '+key+' teamsActive '+mine.length+' off '+offTeams.length+' rankCmp '+cmp);
  console.log('   mine:', mine.map(t=>t+' '+st[idx.get(t)].wins+'-'+st[idx.get(t)].losses).join(' | '));
  console.log('   official order:', offTeams.join(' '));
}
