// bridge.js 自缓存击穿:每次页面加载都取磁盘最新,改 bridge 不用 bump
// 版本、不用重编 exe。必须以「非 defer 外链脚本」在解析期执行——此时
// document.write 注入的 defer 标签才会排进渲染队列的正确位置;换成
// 内联脚本会被 editor.html 的 CSP(script-src 'self')拦掉。
document.write('<script defer src="bridge.js?v=' + Date.now() + '"><\/script>');
