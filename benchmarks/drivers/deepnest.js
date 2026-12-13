// A driver for Deepnest (harness.py, run_deepnest): the real application (deepnest-next, Electron) started by
// Playwright, as its own tests start it, and fed through the window's DeepNest object instead of the dialogs.
//
//   xvfb-run -a node driver.js <deepnest checkout>      job on stdin, result on stdout (one JSON line)
// job:    {sheet: [width, height], parts: [{points: [[x, y], ...], holes: [[[x, y], ...]], count}], config,
//          seconds, seed, firstLayoutSeconds}
// result: {seconds, layouts, sheets: [[{part, x, y, rotation}, ...], ...]}  (a part turned about its origin, then
//          moved; the best layout at the time limit, or the first one when that comes later) or {error}
const fs = require("fs");
const os = require("os");
const path = require("path");

const home = path.resolve(process.argv[2]);
let fail = () => {};
const { _electron: electron } = require(path.join(home, "node_modules", "playwright"));

function ring(points) {
  return points.map(([x, y]) => `${x},${y}`).join(" ");
}

(async () => {
  const job = JSON.parse(fs.readFileSync(0, "utf8"));
  const userData = fs.mkdtempSync(path.join(os.tmpdir(), "deepnest-"));
  fs.writeFileSync(path.join(userData, "settings.json"), JSON.stringify({ showNotifications: false }));
  // What the application says goes to stderr, so a run that fails or hangs shows why.
  const log = (text) => fs.writeSync(2, `[${((Date.now() - begun) / 1000).toFixed(1)}] ${text}\n`);
  const begun = Date.now();
  let result, app;
  const dead = new Promise((_, reject) => { fail = reject; });
  dead.catch(() => {});
  try {
    log(`DISPLAY=${process.env.DISPLAY} launching`);
    app = await electron.launch({
      args: ["--no-sandbox", "--disable-gpu", "--disable-dev-shm-usage", "main.js", `--user-data-dir=${userData}`],
      cwd: home, timeout: 60000,
    });
    app.process().stderr.on("data", (d) => log(`electron: ${String(d).trim().slice(0, 500)}`));
    app.process().on("exit", (code, signal) => { log(`electron exit ${code} ${signal}`); fail(new Error(`Electron ended (${code} ${signal})`)); });
    const watch = (page) => {
      log(`window ${page.url()}`);
      page.on("console", (m) => { if (m.type() === "error" || process.env.DEEPNEST_VERBOSE) log(`console ${m.type()}: ${m.text().slice(0, 300)}`); });
      page.on("pageerror", (e) => {
        log(`pageerror: ${String(e).slice(0, 300)}`);
        // The hidden window does the placing: an error there (its NFP module not loading) means no layout ever comes.
        if (page.url().endsWith("background.html")) fail(new Error(`background window: ${String(e).slice(0, 220)}`));
      });
      page.on("crash", () => { log(`crash ${page.url()}`); fail(new Error(`a Deepnest window crashed: ${page.url()}`)); });
    };
    app.on("window", watch);
    log("launched");
    const win = await app.firstWindow({ timeout: 60000 });
    app.windows().forEach((w) => { if (w !== win) watch(w); });
    watch(win);
    await win.waitForFunction(() => typeof window.nest === "object" && !!window.DeepNest && !!window.config &&
      typeof window.config.getSync === "function", null, { timeout: 60000 });
    log("ready");
    const svgs = job.parts.map((p) =>
      '<svg xmlns="http://www.w3.org/2000/svg">' +
      [p.points, ...p.holes].map((r) => `<polygon points="${ring(r)}"/>`).join("") + "</svg>");
    const sheet = `<svg xmlns="http://www.w3.org/2000/svg"><rect x="0" y="0" width="${job.sheet[0]}" ` +
      `height="${job.sheet[1]}"/></svg>`;
    const started = Date.now();
    const error = await win.evaluate(({ job, svgs, sheet }) => {
      // Deepnest draws from Math.random (this window only); mulberry32 (Tommy Ettinger's public-domain
      // generator) makes a run repeatable.
      let a = job.seed >>> 0;
      Math.random = () => {
        a = (a + 0x6d2b79f5) | 0;
        let t = Math.imul(a ^ (a >>> 15), 1 | a);
        t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
        return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
      };
      const nest = window.DeepNest;
      nest.config(job.config);
      let total = 0;
      for (let i = 0; i < svgs.length; i++) {
        const parts = nest.importsvg(`part${i}`, null, svgs[i]);
        if (parts.length !== 1) return `part ${i} was read as ${parts.length} parts`;
        parts[0].quantity = job.parts[i].count;
        total += job.parts[i].count;
      }
      const sheets = nest.importsvg(null, null, sheet);
      if (sheets.length !== 1) return `the sheet was read as ${sheets.length} parts`;
      sheets[0].sheet = true;
      sheets[0].quantity = total; // unlimited stock
      window.nestLayouts = 0;
      require("electron").ipcRenderer.on("background-response", () => { window.nestLayouts += 1; });
      nest.start(() => {}, () => {});
      return null;
    }, { job, svgs, sheet });
    if (error) throw new Error(error);
    const beat = setInterval(async () => {  // every 15 s: what the application is doing
      const state = await win.evaluate(() => [window.nestLayouts, window.DeepNest.working,
        window.DeepNest.GA && window.DeepNest.GA.population.map((p) => (p.processing ? "p" : p.fitness ? "f" : "-")).join("")])
        .catch((e) => String(e).slice(0, 100));
      log(`state ${JSON.stringify(state)} windows ${app.windows().map((w) => w.url().split("/").pop()).join(",")}`);
    }, 15000);
    beat.unref();
    const take = () => win.evaluate(() => {
      const best = window.DeepNest.nests[0];
      if (best) window.DeepNest.stop();
      return [best || null, window.nestLayouts];
    });
    log("started");
    await Promise.race([win.waitForTimeout(job.seconds * 1000), dead]);
    let [best, layouts] = await take();
    // No layout at the limit: its first one, however late, but not past firstLayoutSeconds (a hung application).
    while (!best) {
      if ((Date.now() - started) / 1000 > job.firstLayoutSeconds) {
        throw new Error(`no layout within ${job.firstLayoutSeconds} s (${layouts} evaluated)`);
      }
      await Promise.race([win.waitForTimeout(500), dead]);
      [best, layouts] = await take();
    }
    log(`taken after ${layouts} layouts`);
    result = {
      seconds: (Date.now() - started) / 1000, layouts, fitness: best.fitness,
      sheets: best.placements.map((s) => s.sheetplacements.map((p) => (
        { part: Number(p.filename.slice(4)), x: p.x, y: p.y, rotation: p.rotation }))),
    };
  } catch (e) {
    log(`failed: ${e && e.stack || e}`);
    result = { error: String(e && e.message || e).slice(0, 300) };
  }
  if (app) await Promise.race([app.close().catch(() => {}), new Promise((r) => setTimeout(r, 10000))]);
  fs.rmSync(userData, { recursive: true, force: true });
  process.stdout.write(JSON.stringify(result) + "\n");
  process.exit(0);
})();
