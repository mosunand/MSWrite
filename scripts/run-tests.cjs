// 统一测试入口:node scripts/run-tests.cjs
// 四轮审查修了 60+ bug 却只有 3 个有回归测试,而且测试默认不构建、
// 没有统一入口 —— MswriteCoreTests 早已抓到过 P0(UTF-32 BOM 截断),
// 没人跑就等于没测。本脚本把三类测试收进一条命令:
//   1. 纯 node .cjs(无浏览器依赖)
//   2. playwright 三件套(未安装则显式 SKIP,不静默)
//   3. C++ 测试(build 目录,cmake 已配置则直接 ctest)
'use strict';
const { spawnSync } = require('child_process');
const path = require('path');
const fs = require('fs');

const root = path.join(__dirname, '..');
const results = [];
let failed = 0, skipped = 0;

function run(label, file, args, opts = {}) {
    const r = spawnSync(file, args, { cwd: root, encoding: 'utf8', ...opts });
    const ok = r.status === 0;
    if (!ok) failed++;
    results.push({ label, ok, skipped: false });
    console.log((ok ? 'PASS ' : 'FAIL ') + label + (r.status === null ? ' (spawn 失败)' : ''));
    if (!ok && r.stdout) console.log(String(r.stdout).split('\n').slice(-12).join('\n'));
    if (!ok && r.stderr) console.log(String(r.stderr).split('\n').slice(-6).join('\n'));
    return ok;
}

// ── 1. 纯 node ──
for (const t of ['test-blank-pattern.cjs', 'test-export-core.cjs', 'test-latex-preference.cjs',
    'test-sv-blank-keep.cjs'])
    run('node/' + t, process.execPath, [path.join('scripts', 'tests', t)]);

// ── 2. playwright(缺依赖显式跳过)──
let havePlaywright = false;
try { require.resolve('playwright', { paths: [root, __dirname] }); havePlaywright = true; } catch (_) {}
if (havePlaywright) {
    for (const t of ['test-math-parser.cjs', 'test-math-renderer.cjs', 'test-code-blocks.cjs'])
        run('node/' + t, process.execPath, [path.join('scripts', t)]);
} else {
    skipped += 3;
    for (const t of ['test-math-parser.cjs', 'test-math-renderer.cjs', 'test-code-blocks.cjs']) {
        results.push({ label: 'node/' + t, ok: null, skipped: true });
        console.log('SKIP node/' + t + '  (npm i playwright 后可用)');
    }
}

// ── 3. C++ 测试(ctest)──
// 测试 exe 链接 Qt6*.dll:主程序靠系统 PATH 上的 Qt bin 才能起,ctest 直接
// spawn 时不一定有(0xc0000139 entry-not-found 的根因)。从 CMakeCache 推导
// Qt bin 目录并前置进 PATH
const buildDir = path.join(root, 'build');
let ctestEnv = process.env;
try {
    const cache = fs.readFileSync(path.join(buildDir, 'CMakeCache.txt'), 'utf8');
    const m = /Qt6_DIR:PATH=(.+)$/m.exec(cache);
    const cm = /CMAKE_CXX_COMPILER:(?:FILEPATH|STRING)=(.+)$/m.exec(cache);
    // 编译器自己的 MinGW 运行时必须最先找到(GCC 13 的 libstdc++ 比 Qt 自带的
    // 新,反序会 0xc0000139 entry-not-found);再是 Qt bin
    const prepend = [];
    if (cm) prepend.push(path.dirname(path.normalize(cm[1].trim())));
    if (m) {
        // Qt6_DIR = <mingw_64>/lib/cmake/Qt6 → 三级向上到 mingw_64 再进 bin
        prepend.push(path.normalize(path.join(m[1].trim(), '..', '..', '..', 'bin')));
    }
    if (prepend.length)
        ctestEnv = { ...process.env, PATH: prepend.join(path.delimiter) + path.delimiter + process.env.PATH };
} catch (_) {}
if (fs.existsSync(path.join(buildDir, 'CTestTestfile.cmake'))) {
    // 打印链路 GUI 测试会在桌面闪真实窗口,用户明确不喜欢:默认排除,
    // 需要全量时 MSWRITE_TEST_ALL=1 再跑
    const args = ['--output-on-failure'];
    const full = process.env.MSWRITE_TEST_ALL === '1';
    if (!full) args.push('-E', 'pws-');
    // 测试 exe 默认不参与常规构建(EXCLUDE_FROM_ALL):这里按需构建
    const testTargets = ['MswriteCoreTests', 'MswriteWriteTrackerTests', 'MswriteToolStreamTests'];
    spawnSync('cmake', ['--build', '.', '--config', 'Release', '--target', ...testTargets],
        { cwd: buildDir, encoding: 'utf8', env: ctestEnv });
    const ctest = spawnSync('ctest', args, { cwd: buildDir, encoding: 'utf8', env: ctestEnv });
    if (!full) console.log('（打印链路 GUI 测试默认跳过;MSWRITE_TEST_ALL=1 跑全量）');
    // 跑完即清理:测试 exe/中间目录不留在 build 里(下次测试按需重建)
    {
        const cleanup = [
            'MswriteCoreTests.exe', 'MswriteWriteTrackerTests.exe', 'MswriteToolStreamTests.exe',
            'MswriteCoreTests_autogen', 'MswriteWriteTrackerTests_autogen', 'MswriteToolStreamTests_autogen', 'Testing',
        ];
        for (const f of cleanup) fs.rmSync(path.join(buildDir, f), { recursive: true, force: true });
    }
    if (ctest.status === 0) {
        results.push({ label: 'ctest(全部 C++ 测试)', ok: true, skipped: false });
        console.log('PASS ctest(全部 C++ 测试)');
    } else {
        failed++;
        results.push({ label: 'ctest(全部 C++ 测试)', ok: false, skipped: false });
        console.log('FAIL ctest(全部 C++ 测试)');
        const tail = String(ctest.stdout || '').split('\n').filter(l => /Failed|Passed|\*\*\*/.test(l));
        console.log(tail.join('\n') || String(ctest.stderr).slice(-800));
    }
} else {
    skipped++;
    results.push({ label: 'ctest', ok: null, skipped: true });
    console.log('SKIP ctest(build 目录未配置)');
}

console.log('──────────────────');
console.log(`总计: ${results.filter(r => r.ok === true).length} 通过, ${failed} 失败, ${skipped} 跳过`);
process.exit(failed ? 1 : 0);
