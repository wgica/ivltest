// 赛季清单：数据文件、上一赛季（先验来源）、展示名、页面副标题
export const SEASONS = {
  '2026-summer': {
    key: '2026-summer', data: 'data/ivl_2026-summer_matches.json', prev: 'data/ivl_2025-autumn_matches.json',
    title: '2026 IVL 夏季赛', short: '2026夏', file: 'ivl_2026_summer_replay.html',
    subtitle: '6 月 5 日揭幕战 → 8 月 2 日收官战 · 逐场回放真实积分榜，并同步给出模型对前四席位的实时预测'
  },
  '2025-autumn': {
    key: '2025-autumn', data: 'data/ivl_2025-autumn_matches.json', prev: 'data/ivl_2025-summer_matches.json',
    title: '2025 IVL 秋季赛', short: '2025秋', file: 'ivl_2025_autumn_replay.html',
    subtitle: '10 月 2 日揭幕战 → 11 月 30 日收官战 · 逐场回放常规赛真实积分榜，并同步给出模型对前四席位的实时预测'
  },
  '2025-summer': {
    key: '2025-summer', data: 'data/ivl_2025-summer_matches.json', prev: 'data/ivl_2024-autumn_matches.json',
    title: '2025 IVL 夏季赛', short: '2025夏', file: 'ivl_2025_summer_replay.html',
    subtitle: '6 月 6 日揭幕战 → 8 月 9 日收官战 · 逐场回放常规赛真实积分榜，并同步给出模型对前四席位的实时预测'
  },
  '2024-autumn': {
    key: '2024-autumn', data: 'data/ivl_2024-autumn_matches.json', prev: 'data/ivl_2024-summer_matches.json',
    title: '2024 IVL 秋季赛', short: '2024秋', file: 'ivl_2024_autumn_replay.html',
    subtitle: '10 月 4 日揭幕战 → 12 月 8 日收官战 · 逐场回放常规赛真实积分榜，并同步给出模型对前四席位的实时预测'
  }
}
