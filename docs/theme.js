/* Runs before first paint so a saved light/dark choice never flashes the other
 * theme. No saved choice means "follow the system". */
try {
  var saved = localStorage.getItem('pinscope-theme');
  if (saved === 'light' || saved === 'dark') document.documentElement.dataset.theme = saved;
} catch (e) { /* storage unavailable: follow the system */ }
