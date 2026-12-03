import https from 'node:https';
function get(url){ return new Promise((res, rej) => { https.get(url, r => { let b=''; r.on('data',d=>b+=d); r.on('end',()=>{ try{ res(JSON.parse(b)); }catch(e){ res({raw:b.slice(0,200)}); } }); }).on('error', rej); }); }
const out = {};
for (const [k, u] of Object.entries({ s2025autumn: '7EANbfKq3heK', s2025summer: 'fiCUKmHEdHdR' })) {
  const sched = await get('https://comp-sync.webapp.163.com/h55_schedule_result/free_convey?competition_uuid=' + u);
  const names = new Set();
  const walk = (o) => { if (!o) return; if (Array.isArray(o)) return o.forEach(walk); if (typeof o === 'object') { for (const key of Object.keys(o)) { if (/camp1Abbr|camp2Abbr/.test(key) && typeof o[key] === 'string') names.add(o[key]); walk(o[key]); } } };
  walk(sched);
  out[k] = [...names].join(',');
}
console.log(JSON.stringify(out));
