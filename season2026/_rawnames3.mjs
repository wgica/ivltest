import https from 'node:https';
const SEASONS = {
  '2024-summer':'7wgUq3L2TquC','2024-autumn':'9tLQZxVkGRxE','2025-summer':'fiCUKmHEdHdR','2025-autumn':'7EANbfKq3heK','2026-summer':'7sZpzC2BLRVq','2026-autumn':'DoxM4ZyMUhcu'
};
const get=(u)=>new Promise((res,rej)=>{https.get(u,{headers:{'User-Agent':'Mozilla/5.0'}},r=>{let b='';r.on('data',d=>b+=d);r.on('end',()=>res(b));}).on('error',rej);});
for (const [k,u] of Object.entries(SEASONS)) {
  const txt = await get('https://comp-sync.webapp.163.com/h55_team_ranking/free_convey?competition_uuid=' + u);
  let j; try { j = JSON.parse(txt); } catch(e){ console.log(k,'parse fail'); continue; }
  const rows = j.data && j.data.data ? j.data.data : (j.data || j);
  const arr = Array.isArray(rows) ? rows : [];
  console.log('== ' + k + ' n=' + arr.length + ' keys=' + (arr[0]?Object.keys(arr[0]).join(','):'-'));
  console.log('   ' + arr.map(r => (r.teamID||'?') + ':' + (r.teamAbbr||r.teamNameEng||r.teamName) + ' W' + r.winAmount + '-L' + r.loseAmount).join(' | '));
}
