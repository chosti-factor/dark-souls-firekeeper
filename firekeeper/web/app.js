"use strict";
/* Firekeeper front end: plain JavaScript, no build step. */

const $ = (s, el = document) => el.querySelector(s);
const $$ = (s, el = document) => [...el.querySelectorAll(s)];
const h = (tag, attrs = {}, ...kids) => {
  const el = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (v === null || v === undefined || v === false) continue;
    if (k === "class") el.className = v;
    else if (k.startsWith("on")) el.addEventListener(k.slice(2), v);
    else if (k === "html") el.innerHTML = v;
    else el.setAttribute(k, v === true ? "" : v);
  }
  for (const kid of kids.flat()) if (kid !== null && kid !== undefined && kid !== false)
    el.append(kid instanceof Node ? kid : document.createTextNode(String(kid)));
  return el;
};

// Let replaceChildren/append skip optional parts given as null/false.
for (const m of ["replaceChildren", "append"]) {
  const orig = Element.prototype[m];
  Element.prototype[m] = function (...kids) {
    return orig.apply(this, kids.flat().filter((k) => k !== null && k !== undefined && k !== false));
  };
}

const api = {
  async get(url, params = {}) {
    const q = new URLSearchParams(params).toString();
    return this._handle(await fetch(url + (q ? "?" + q : "")));
  },
  async post(url, body = {}) {
    return this._handle(await fetch(url, {
      method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(body) }));
  },
  async _handle(res) {
    const data = await res.json().catch(() => ({ error: res.statusText }));
    if (!res.ok) throw new Error(data.error || res.statusText);
    return data;
  },
};

function toast(msg, isError = false, ms = 4500) {
  const t = $("#toast");
  t.textContent = msg;
  t.classList.toggle("error", isError);
  t.classList.remove("hidden");
  clearTimeout(toast._t);
  toast._t = setTimeout(() => t.classList.add("hidden"), isError ? 9000 : ms);
}
const fail = (e) => toast(e.message || String(e), true);

function dialog(title, bodyNodes, okLabel = "OK") {
  const dlg = $("#dialog");
  $("#dlg-title").textContent = title;
  const body = $("#dlg-body");
  body.replaceChildren(...[bodyNodes].flat());
  $("#dlg-ok").textContent = okLabel;
  dlg.showModal();
  const first = body.querySelector("input");
  if (first) first.focus();
  return new Promise((resolve) => {
    dlg.addEventListener("close", () => resolve(dlg.returnValue === "ok"), { once: true });
  });
}

const S = {
  status: null, files: null,
  doc: null, param: null, rows: [], rowId: null, eventId: null,
  plan: null, sourceOrder: [],
};
const short = (p) => (p || "").replace(/^.*[\\/](mods)[\\/]/i, "…\\mods\\");

/* ============================== tabs ============================== */
$$(".tabs button").forEach((b) => b.addEventListener("click", () => showView(b.dataset.view)));
function showView(name) {
  $$(".tabs button").forEach((b) => b.classList.toggle("active", b.dataset.view === name));
  $$(".view").forEach((v) => v.classList.toggle("active", v.id === "view-" + name));
  if (name === "merge") renderMergeSetup();
  if (name === "settings") renderSettings();
}

/* ============================== boot ============================== */
async function boot() {
  try {
    S.status = await api.get("/api/status");
    const game = S.status.games.find((g) => g.id === S.status.settings.game);
    $("#game-name").textContent = game ? game.name : "";
    const rd = S.status.refdata;
    const banner = $("#setup-banner");
    if (!rd.paramdex || !rd.emedf) {
      banner.replaceChildren("Reference data missing: field and event names won't show. ",
        h("a", { onclick: () => showView("settings") }, "Import it in Settings"));
      banner.classList.remove("hidden");
    } else banner.classList.add("hidden");
    await loadFiles();
  } catch (e) { fail(e); }
}

/* ============================== editor: files ============================== */
async function loadFiles() {
  $("#file-tree").replaceChildren(h("div", { class: "subtle", style: "padding:8px" }, "Scanning mods…"));
  S.files = await api.get("/api/files");
  renderFiles();
}

function renderFiles() {
  const f = $("#file-filter").value.toLowerCase();
  const tree = $("#file-tree");
  tree.replaceChildren();
  for (const t of S.files.targets) {
    const items = [];
    if (t.vanilla.path) items.push({ label: "Vanilla", path: t.vanilla.path, dot: "vanilla", meta: "" });
    for (const s of t.sources) items.push({ label: s.name, path: s.path, dot: s.deployed ? "deployed" : "off",
      meta: s.deployed ? "deployed" : "" });
    const shown = items.filter((i) => !f || t.target.toLowerCase().includes(f) || i.label.toLowerCase().includes(f));
    if (!shown.length) continue;
    const g = h("div", { class: "group" }, h("div", { class: "group-title" }, t.target));
    for (const i of shown) {
      const el = h("div", { class: "item" + (S.doc && S.doc.path === i.path ? " selected" : ""), title: i.path,
        onclick: () => openDoc(i.path) },
        h("span", { class: "dot " + i.dot }), h("span", { class: "label" }, i.label),
        i.meta ? h("span", { class: "meta" }, i.meta) : null);
      g.append(el);
    }
    tree.append(g);
  }
  if (!tree.children.length) tree.append(h("div", { class: "subtle", style: "padding:8px" },
    S.files.targets.length ? "No match." : "No mod files found. Check the folders in Settings."));
}
$("#file-filter").addEventListener("input", renderFiles);
$("#files-toggle").addEventListener("click", () => document.body.classList.toggle("files-collapsed"));
$("#open-path-btn").addEventListener("click", () => {
  const p = $("#open-path").value.trim().replace(/^"|"$/g, "");
  if (p) openDoc(p);
});

async function confirmLeave() {
  if (!S.doc || !S.doc.dirty) return true;
  return dialog("Unsaved changes", h("p", {}, "You have unsaved changes in this file. Discard them?"), "Discard");
}

async function openDoc(path, keep = false) {
  if (!keep && !(await confirmLeave())) return;
  if (!keep && S.doc && S.doc.dirty) await api.post("/api/discard", { path: S.doc.path });
  try {
    S.doc = await api.post("/api/open", { path });
    document.body.classList.add("files-collapsed");
    if (!keep) { S.param = null; S.rowId = null; S.eventId = null; }
    renderFiles();
    renderDocBar();
    renderItems();
    if (!keep) {
      $("#rows-pane").classList.add("hidden");
      $("#detail").replaceChildren(h("div", { class: "empty" },
        h("h2", {}, S.doc.kind === "params" ? "Pick a param" : "Pick an event"),
        h("p", {}, S.doc.vanilla ? "Highlights show what differs from vanilla." :
          "No vanilla copy found for this file, so changes can't be highlighted.")));
    }
  } catch (e) { fail(e); }
}

function renderDocBar() {
  const d = S.doc;
  $("#docbar").classList.toggle("hidden", !d);
  if (!d) return;
  $("#doc-target").textContent = d.target || "File";
  $("#doc-path").textContent = d.path;
  $("#doc-path").title = d.path;
  $("#dirty-flag").classList.toggle("hidden", !d.dirty);
  $("#save-btn").disabled = !d.dirty;
  $("#discard-btn").disabled = !d.dirty;
}

$("#save-btn").addEventListener("click", async () => {
  const ok = await dialog("Save file", [h("p", {}, "Overwrite this file with your changes?"),
    h("code", {}, S.doc.path), h("p", { class: "hint" }, "A backup of the current file is kept in Firekeeper's backups folder first.")], "Save");
  if (!ok) return;
  try {
    const r = await api.post("/api/save", { path: S.doc.path });
    toast("Saved.\nBackup: " + (r.backup || "(new file)"));
    await openDoc(S.doc.path, true);
    if (S.param) await selectParam(S.param, true);
  } catch (e) { fail(e); }
});
$("#discard-btn").addEventListener("click", async () => {
  if (!(await dialog("Discard changes", h("p", {}, "Throw away all unsaved changes to this file?"), "Discard"))) return;
  await api.post("/api/discard", { path: S.doc.path });
  await openDoc(S.doc.path, true);
  if (S.param) await selectParam(S.param, true);
});

/* ============================== editor: params / events ============================== */
function renderItems() {
  const d = S.doc;
  $("#items-pane").classList.remove("hidden");
  $("#items-head").textContent = d.kind === "params" ? `Params (${d.params.length})` : `Events (${d.events.length})`;
  const f = $("#item-filter").value.toLowerCase();
  const list = $("#item-list");
  list.replaceChildren();
  if (d.kind === "params") {
    for (const p of d.params) {
      if (f && !p.name.toLowerCase().includes(f)) continue;
      const pills = [];
      if (p.changed) pills.push(h("span", { class: "pill changed", title: "rows changed vs vanilla" }, "~" + p.changed));
      if (p.added) pills.push(h("span", { class: "pill added", title: "rows added" }, "+" + p.added));
      if (p.removed) pills.push(h("span", { class: "pill removed", title: "rows removed" }, "−" + p.removed));
      if (p.dirty) pills.push(h("span", { class: "pill warn" }, "edited"));
      list.append(h("div", { class: "item" + (p.name === S.param ? " selected" : "") + (p.changed || p.added ? " st-changed" : ""),
        onclick: () => selectParam(p.name), title: p.type + (p.has_def ? "" : " (no definition: raw bytes)") },
        h("span", { class: "label" }, p.name), ...pills));
    }
  } else {
    for (const e of d.events) {
      if (f && !String(e.id).includes(f)) continue;
      list.append(h("div", { class: "item st-" + e.status + (e.id === S.eventId ? " selected" : ""),
        onclick: () => selectEvent(e.id) },
        h("span", { class: "id" }, e.id), h("span", { class: "label subtle" }, e.lines + " lines"),
        e.status !== "same" ? h("span", { class: "pill " + e.status }, e.status) : null));
    }
    if (d.removed && d.removed.length && !f)
      list.append(h("div", { class: "subtle", style: "padding:8px" }, "Removed vs vanilla: " + d.removed.join(", ")));
  }
}
$("#item-filter").addEventListener("input", renderItems);

async function selectParam(name, keepRow = false) {
  S.param = name;
  if (!keepRow) S.rowId = null;
  renderItems();
  try {
    const r = await api.get("/api/rows", { path: S.doc.path, param: name });
    S.rows = r.rows;
    $("#rows-pane").classList.remove("hidden");
    $("#rows-head").textContent = `${name} (${r.rows.length})`;
    renderRows();
    if (S.rowId !== null) await selectRow(S.rowId);
    else $("#detail").replaceChildren(h("div", { class: "empty" }, h("h2", {}, "Pick a row"),
      h("p", {}, "Rows a mod changed are marked yellow, added rows green.")));
  } catch (e) { fail(e); }
}

function renderRows() {
  const f = $("#row-filter").value.toLowerCase().trim();
  const only = $("#rows-changed").checked;
  const list = $("#row-list");
  const frag = document.createDocumentFragment();
  let n = 0;
  for (const r of S.rows) {
    if (only && r.status === "same") continue;
    if (f && !String(r.id).startsWith(f) && !r.name.toLowerCase().includes(f) && !r.file_name.toLowerCase().includes(f)) continue;
    if (++n > 3000) { frag.append(h("div", { class: "subtle", style: "padding:8px" }, "Showing first 3000. Narrow the search.")); break; }
    frag.append(h("div", { class: `item st-${r.status}` + (r.id === S.rowId ? " selected" : ""), "data-id": r.id,
      onclick: () => selectRow(r.id), title: r.file_name !== r.name && r.file_name ? "Name in file: " + r.file_name : null },
      h("span", { class: "id" }, r.id), h("span", { class: "label" }, r.name || h("span", { class: "subtle" }, "(no name)"))));
  }
  list.replaceChildren(frag);
}
$("#row-filter").addEventListener("input", renderRows);
$("#rows-changed").addEventListener("change", renderRows);

function fmt(v) {
  if (v === null || v === undefined) return "—";
  if (Array.isArray(v)) return v.join(", ");
  return String(v);
}

async function selectRow(id) {
  S.rowId = id;
  $$("#row-list .item").forEach((el) => el.classList.toggle("selected", Number(el.dataset.id) === id));
  try {
    const r = await api.get("/api/row", { path: S.doc.path, param: S.param, id });
    renderRow(r);
  } catch (e) { fail(e); }
}

function renderRow(r) {
  const det = $("#detail");
  const showAll = !$("#detail").dataset.onlyChanged;
  const head = h("div", { class: "rowhead" },
    h("h2", {}, `${r.id} · ${r.name || "(no name)"}`),
    r.file_name && r.file_name !== r.name ? h("span", { class: "subtle" }, "in file: " + r.file_name) : null,
    h("div", { class: "actions" },
      h("button", { class: "btn small", onclick: () => rowOp("duplicate", r) }, "Duplicate…"),
      h("button", { class: "btn small", onclick: () => rowOp("rename", r) }, "Rename…"),
      r.vanilla_exists ? h("button", { class: "btn small", onclick: () => rowOp("revert", r) }, "Revert to vanilla") : null,
      h("button", { class: "btn small danger", onclick: () => rowOp("delete", r) }, "Delete")));
  const filterBox = h("input", { class: "search", style: "margin:0;max-width:280px", placeholder: "Filter fields…" });
  const onlyBox = h("input", { type: "checkbox" });
  const toolbar = h("div", { class: "toolbar" }, filterBox,
    h("label", { class: "chk" }, onlyBox, " only fields that differ from vanilla"),
    !r.vanilla_exists ? h("span", { class: "pill added" }, "row not in vanilla") : null);
  const tbody = h("tbody");
  const table = h("table", { class: "fields" },
    h("thead", {}, h("tr", {}, h("th", {}, "Field"), h("th", {}, "Value"), h("th", {}, "Vanilla"),
      h("th", {}, "Type"), h("th", {}, "Description"))), tbody);
  const rows = r.fields.map((f) => {
    const differs = r.vanilla_exists && fmt(f.vanilla) !== fmt(f.value);
    const tr = h("tr", { class: differs ? "modded" : "" },
      h("td", { class: "fname" }, f.label, f.label !== f.name ? h("small", {}, f.name) : null),
      h("td", {}, editor(f, r), f.refs && f.refs.length ? h("span", { class: "refs" }, "→ " + f.refs.map((x) => x.name || x.param).join(", ")) : null),
      h("td", { class: "fvan" + (differs ? " diff" : "") }, r.vanilla_exists ? fmt(f.vanilla) : ""),
      h("td", { class: "ftype" }, f.type),
      h("td", { class: "fdesc" }, f.description || ""));
    tr._search = (f.label + " " + f.name + " " + (f.description || "")).toLowerCase();
    tr._differs = differs;
    return tr;
  });
  const apply = () => {
    const q = filterBox.value.toLowerCase();
    tbody.replaceChildren(...rows.filter((tr) => (!q || tr._search.includes(q)) && (!onlyBox.checked || tr._differs)));
  };
  filterBox.addEventListener("input", apply);
  onlyBox.addEventListener("change", apply);
  apply();
  det.replaceChildren(head, r.description ? h("p", { class: "param-desc" }, r.description) : null, toolbar, table);
}

function editor(f, r) {
  const commit = async (value, el) => {
    try {
      const updated = await api.post("/api/set", { path: S.doc.path, param: S.param, id: r.id, field: f.name, value });
      S.doc.dirty = true;
      markParamDirty();
      renderRow(updated);
      const row = S.rows.find((x) => x.id === r.id);
      if (row && row.status === "same") { row.status = "changed"; renderRows(); }
    } catch (e) { if (el) el.classList.add("err"); fail(e); }
  };
  if (!f.editable) return h("span", { class: "mono subtle", title: "padding / reserved bytes" }, fmt(f.value));
  if (f.enum) {
    const sel = h("select", { class: "val", onchange: (e) => commit(Number(e.target.value), e.target) });
    let found = false;
    for (const [v, name] of f.enum) {
      const o = h("option", { value: v }, `${v} · ${name}`);
      if (v === f.value) { o.selected = true; found = true; }
      sel.append(o);
    }
    if (!found) sel.prepend(h("option", { value: f.value, selected: true }, `${f.value} · (unknown)`));
    return sel;
  }
  if (f.is_bool && (f.value === 0 || f.value === 1)) {
    return h("input", { type: "checkbox", checked: f.value === 1, onchange: (e) => commit(e.target.checked ? 1 : 0) });
  }
  const inp = h("input", { class: "val", value: fmt(f.value) });
  const original = inp.value;
  const go = () => { if (inp.value.trim() !== original) commit(inp.value.trim(), inp); };
  inp.addEventListener("keydown", (e) => { if (e.key === "Enter") inp.blur(); if (e.key === "Escape") { inp.value = original; inp.blur(); } });
  inp.addEventListener("blur", go);
  return inp;
}

function markParamDirty() {
  const p = S.doc.params && S.doc.params.find((x) => x.name === S.param);
  if (p) p.dirty = true;
  renderDocBar();
  renderItems();
}

async function rowOp(op, r) {
  let body = { path: S.doc.path, param: S.param, id: r.id, op };
  if (op === "duplicate") {
    const inp = h("input", { type: "number", value: r.id + 1 });
    if (!(await dialog("Duplicate row", [h("p", {}, `Copy row ${r.id} to a new row ID:`), inp], "Duplicate"))) return;
    body.new_id = Number(inp.value);
  } else if (op === "rename") {
    const inp = h("input", { value: r.file_name || r.name });
    if (!(await dialog("Rename row", [h("p", {}, "Name stored in the file:"), inp], "Rename"))) return;
    body.name = inp.value;
  } else if (op === "delete") {
    if (!(await dialog("Delete row", h("p", {}, `Delete row ${r.id}? You can still discard before saving.`), "Delete"))) return;
  } else if (op === "revert") {
    if (!(await dialog("Revert row", h("p", {}, `Reset every field of row ${r.id} to its vanilla value?`), "Revert"))) return;
  }
  try {
    const res = await api.post("/api/row-op", body);
    S.doc.dirty = true;
    markParamDirty();
    S.rowId = res.id;
    await selectParam(S.param, true);
    if (res.id === null) $("#detail").replaceChildren(h("div", { class: "empty" }, h("h2", {}, "Row deleted")));
  } catch (e) { fail(e); }
}

async function selectEvent(id) {
  S.eventId = id;
  renderItems();
  $("#rows-pane").classList.add("hidden");
  try {
    const e = await api.get("/api/event", { path: S.doc.path, id });
    let n = 0;
    const lines = e.lines.map((l) => h("div", { class: l.tag },
      h("span", { class: "ln" }, l.tag === "removed" ? "" : ++n), l.text));
    const counts = { added: 0, removed: 0 };
    e.lines.forEach((l) => { if (counts[l.tag] !== undefined) counts[l.tag]++; });
    $("#detail").replaceChildren(
      h("div", { class: "rowhead" }, h("h2", {}, `Event ${e.id}`),
        counts.added ? h("span", { class: "pill added" }, `+${counts.added} vs vanilla`) : null,
        counts.removed ? h("span", { class: "pill removed" }, `−${counts.removed} vs vanilla`) : null,
        e.parameters.length ? h("span", { class: "subtle" }, `${e.parameters.length} parameter slots`) : null),
      S.doc.has_defs ? null : h("p", { class: "hint" }, "Import DarkScript3's reference data in Settings to see instruction names."),
      h("p", { class: "hint" }, "Event scripts are read-only here: merge them in the Merge tab, or edit them in DarkScript3."),
      h("div", { class: "event-lines" }, lines));
  } catch (err) { fail(err); }
}

/* ============================== merge ============================== */
async function renderMergeSetup() {
  if (!S.files) await loadFiles();
  const sel = $("#merge-target");
  const current = sel.value;
  sel.replaceChildren();
  for (const t of S.files.targets) {
    if (!t.sources.length) continue;
    sel.append(h("option", { value: t.target }, `${t.target}  (${t.sources.length} mod${t.sources.length > 1 ? "s" : ""})`));
  }
  if (current) sel.value = current;
  else if ([...sel.options].some((o) => o.value === "param/GameParam/GameParam.parambnd.dcx"))
    sel.value = "param/GameParam/GameParam.parambnd.dcx";
  targetChanged(false);
}
$("#merge-target").addEventListener("change", () => targetChanged(true));

function targetChanged(reset) {
  const t = S.files.targets.find((x) => x.target === $("#merge-target").value);
  if (!t) return;
  $("#merge-vanilla").replaceChildren("Vanilla: ", t.vanilla.path ? h("code", {}, t.vanilla.path) : h("b", {}, "not found"),
    t.vanilla.path ? h("span", { class: "subtle" }, ` (${t.vanilla.how})`) : "");
  if (reset || !S.sourceOrder.length || S.sourceOrder.target !== t.target) {
    S.sourceOrder = t.sources.map((s) => ({ ...s, on: s.deployed }));
    // your own merge usually goes last so its edits win
    S.sourceOrder.sort((a, b) => (a.deployed - b.deployed));
    S.sourceOrder.target = t.target;
    $("#plan-out").replaceChildren();
  }
  renderSources();
}

function renderSources() {
  const ol = $("#merge-sources");
  ol.replaceChildren(...S.sourceOrder.map((s, i) => h("li", { class: s.on ? "" : "off" },
    h("span", { class: "num" }, i + 1),
    h("input", { type: "checkbox", checked: s.on, onchange: (e) => { s.on = e.target.checked; renderSources(); } }),
    h("span", { class: "name", title: s.path }, s.name, " ", s.deployed ? h("span", { class: "pill added" }, "deployed") : null),
    h("button", { class: "btn small mv", title: "Lower priority", disabled: i === 0, onclick: () => move(i, -1) }, "↑"),
    h("button", { class: "btn small mv", title: "Higher priority", disabled: i === S.sourceOrder.length - 1, onclick: () => move(i, 1) }, "↓"))));
}
function move(i, d) {
  const a = S.sourceOrder;
  [a[i], a[i + d]] = [a[i + d], a[i]];
  renderSources();
}

$("#plan-btn").addEventListener("click", async () => {
  const sources = S.sourceOrder.filter((s) => s.on).map((s) => ({ path: s.path, name: s.name }));
  const out = $("#plan-out");
  out.replaceChildren(h("div", { class: "card subtle" }, "Comparing mods with vanilla…"));
  try {
    S.plan = await api.post("/api/plan", { target: $("#merge-target").value, sources });
    await renderPlan();
  } catch (e) { out.replaceChildren(); fail(e); }
});

async function renderPlan() {
  const p = S.plan;
  const out = $("#plan-out");
  const cards = [];

  // summary
  const grid = h("div", { class: "summary-grid" });
  for (const s of p.sources) {
    const sm = p.summary[s] || {};
    const items = p.kind === "params"
      ? Object.entries(sm).map(([k, v]) => h("li", {}, `${k}: ${v} change${v > 1 ? "s" : ""}`))
      : Object.entries(sm).filter(([, v]) => v).map(([k, v]) => h("li", {}, `${v} event${v > 1 ? "s" : ""} ${k}`));
    const det = h("details", {}, h("summary", {}, "Show changes"));
    det.addEventListener("toggle", () => det.open && loadChanges(det, s), { once: true });
    grid.append(h("div", { class: "src" }, h("b", {}, s), items.length ? h("ul", {}, items) : h("span", { class: "subtle" }, "no changes vs vanilla"), det));
  }
  cards.push(h("div", { class: "card" }, h("h2", {}, "3 · What each mod changes"), grid));

  // warnings
  if (p.kind === "events" && p.not_started && p.not_started.length) {
    const box = h("div", { class: "card" }, h("h2", {}, "Events that would never run"),
      h("p", { class: "hint" }, "These events come from a mod, but nothing in the merged file starts them. Usually another mod " +
        "removed the start-up line they rely on. Tick to add it back to event 0."));
    for (const w of p.not_started) {
      box.append(h("div", { class: "warnbox" }, h("label", { class: "chk" },
        h("input", { type: "checkbox", checked: true, "data-restore": w.event }),
        h("b", {}, ` Event ${w.event}`), h("span", { class: "subtle" }, ` from ${w.sources.join(", ")}`)),
        w.vanilla_line ? h("div", { class: "mono subtle", style: "margin-top:4px" }, "Adds: " + w.vanilla_line) : null));
    }
    cards.push(box);
  }
  if (p.kind === "params" && p.missing_params && p.missing_params.length) {
    cards.push(h("div", { class: "card warnbox" }, "Skipped params that vanilla doesn't have: " +
      p.missing_params.map((x) => `${x[1]} (${x[0]})`).join(", ")));
  }
  if (p.kind === "events" && p.combined && Object.keys(p.combined).length) {
    const lst = Object.entries(p.combined).map(([eid, c]) => h("li", {}, `Event ${eid}: combined line by line (${c.lines} lines)` +
      (c.conflicts.length ? `, ${c.conflicts.length} overlapping edit(s): ` + c.conflicts.map((x) => `${x.won} over ${x.lost}`).join("; ") : ", no overlaps")));
    cards.push(h("div", { class: "card" }, h("h2", {}, "Start-up events combined"),
      h("p", { class: "hint" }, "Several mods edit these events. Their lines were merged instead of one mod replacing the other."),
      h("ul", {}, lst)));
  }

  // conflicts
  const cc = h("div", { class: "card" }, h("h2", {}, `4 · Conflicts (${p.conflicts.length})`));
  if (!p.conflicts.length) cc.append(h("p", { class: "ok-note" }, "No conflicts: no two mods change the same thing in different ways."));
  else {
    cc.append(h("p", { class: "hint" }, "Two or more mods set these to different values. Pick which one to keep."));
    const tb = h("tbody");
    for (const c of p.conflicts) {
      const opts = h("div", {});
      for (const o of c.options) {
        opts.append(h("label", { class: "opt" }, h("input", { type: "radio", name: "c-" + c.key, value: o.source,
          checked: o.source === c.chosen, "data-key": c.key }), h("span", {}, o.source), h("span", { class: "v" }, o.value)));
      }
      tb.append(h("tr", {}, h("td", {}, c.where, h("div", { class: "subtle" }, c.field)),
        h("td", { class: "mono subtle" }, c.base), h("td", {}, opts, c.note ? h("div", { class: "hint" }, c.note) : null)));
    }
    cc.append(h("table", { class: "conflicts" }, h("thead", {}, h("tr", {}, h("th", {}, "Where"), h("th", {}, "Vanilla"), h("th", {}, "Choose"))), tb));
  }
  cards.push(cc);

  // output
  const outs = await api.get("/api/outputs", { target: p.target });
  const sel = h("select", {});
  for (const o of outs.outputs) sel.append(h("option", { value: o.path }, o.label));
  sel.append(h("option", { value: "" }, "Another path…"));
  const custom = h("input", { class: "search hidden", style: "margin:8px 0 0;width:100%", placeholder: "Full path of the file to write" });
  const pathShow = h("code", { class: "subtle" });
  const refresh = () => { custom.classList.toggle("hidden", sel.value !== ""); pathShow.textContent = sel.value || ""; };
  sel.addEventListener("change", refresh);
  refresh();
  const write = h("button", { class: "btn primary", style: "margin-top:12px" }, "Write merged file");
  write.addEventListener("click", () => applyPlan(sel.value || custom.value.trim()));
  cards.push(h("div", { class: "card" }, h("h2", {}, "5 · Write the result"),
    h("p", { class: "hint" }, "The merged file is built from vanilla plus everything above. If the file exists, a backup is made first. " +
      "Writing into a deployed Vortex mod takes effect in the game right away (Vortex uses links)."),
    sel, custom, h("div", { style: "margin-top:6px" }, pathShow), write));
  out.replaceChildren(...cards);
}

async function loadChanges(det, source) {
  const box = h("div", { class: "subtle" }, "Loading…");
  det.append(box);
  try {
    const r = await api.get("/api/plan/changes", { plan: S.plan.plan, source });
    const rows = r.changes.map((c) => S.plan.kind === "params"
      ? h("tr", {}, h("td", {}, c.param), h("td", {}, `${c.row} ${c.row_name}`), h("td", {}, c.field),
        h("td", { class: "mono" }, `${c.base} → ${c.value}`), h("td", { class: c.winner === source ? "ok-note" : "subtle" }, c.winner === source ? "kept" : "overridden"))
      : h("tr", {}, h("td", {}, "Event " + c.event), h("td", {}, c.what), h("td", { class: c.winner === source ? "ok-note" : "subtle" }, c.winner === source ? "kept" : "via " + c.winner)));
    box.replaceWith(h("div", { style: "max-height:300px;overflow:auto" }, h("table", { class: "changes-table" }, h("tbody", {}, rows)),
      r.truncated ? h("div", { class: "subtle" }, "Showing the first entries only.") : null));
  } catch (e) { box.textContent = e.message; }
}

async function applyPlan(output) {
  if (!output) return toast("Choose where to write the merged file.", true);
  const choices = {};
  $$("#plan-out input[type=radio]:checked").forEach((r) => { choices[r.dataset.key] = r.value; });
  const restore = $$("#plan-out input[data-restore]:checked").map((x) => Number(x.dataset.restore));
  const ok = await dialog("Write merged file", [h("p", {}, "Write the merged result to:"), h("code", {}, output),
    h("p", { class: "hint" }, "If this file exists it will be replaced (a backup is kept).")], "Write");
  if (!ok) return;
  try {
    const r = await api.post("/api/apply", { plan: S.plan.plan, choices, restore_inits: restore, output });
    toast("Merged file written.\n" + Object.entries(r.stats).map(([k, v]) => `${k.replace(/_/g, " ")}: ${v}`).join(", ") +
      (r.backup ? "\nBackup: " + r.backup : ""), false, 9000);
    S.files = null;
    await loadFiles();
  } catch (e) { fail(e); }
}

/* ============================== settings ============================== */
async function renderSettings() {
  try {
    S.status = await api.get("/api/status");
    const st = S.status.settings;
    $("#game-list").replaceChildren(...S.status.games.map((g) => h("div", { class: "game" + (g.id === st.game ? " on" : "") },
      h("b", {}, g.name), " ", g.supported ? h("span", { class: "pill added" }, "supported") : h("span", { class: "pill" }, "planned"),
      g.notes.length ? h("ul", {}, g.notes.map((n) => h("li", {}, n))) : null)));
    $("#set-game-dir").value = st.game_dir || "";
    $("#set-vortex-dir").value = st.vortex_mods_dir || "";
    $("#set-extra").value = (st.extra_dirs || []).join("\n");
    const rd = S.status.refdata;
    $("#ref-status").replaceChildren(
      h("div", {}, rd.paramdex ? "✔ Param definitions imported" : "✘ Param definitions missing"),
      h("div", {}, rd.emedf ? "✔ Event instruction names imported" : "✘ Event instruction names missing"));
    if (!S.files) await loadFiles();
    const tb = h("tbody");
    for (const t of S.files.targets) {
      tb.append(h("tr", {}, h("td", { class: "mono" }, t.target), h("td", { class: "mono subtle", title: t.vanilla.path || "" }, short(t.vanilla.path) || "—"),
        h("td", { class: "subtle" }, t.vanilla.how)));
    }
    $("#vanilla-table").replaceChildren(h("table", { class: "vtable" },
      h("thead", {}, h("tr", {}, h("th", {}, "Game file"), h("th", {}, "Vanilla copy"), h("th", {}, "How"))), tb));
  } catch (e) { fail(e); }
}
$("#save-settings").addEventListener("click", async () => {
  try {
    await api.post("/api/settings", { game_dir: $("#set-game-dir").value.trim(), vortex_mods_dir: $("#set-vortex-dir").value.trim(),
      extra_dirs: $("#set-extra").value.split("\n").map((x) => x.trim()).filter(Boolean) });
    toast("Settings saved.");
    S.files = null;
    await boot();
    await renderSettings();
  } catch (e) { fail(e); }
});
$("#import-ref").addEventListener("click", async () => {
  try {
    const r = await api.post("/api/import-refdata", { paramdex_tool: $("#ref-paramdex").value.trim(), emedf_tool: $("#ref-emedf").value.trim() });
    toast(r.done.join("\n") || "Nothing to import: enter a folder.");
    await boot();
    await renderSettings();
  } catch (e) { fail(e); }
});

window.addEventListener("beforeunload", (e) => { if (S.doc && S.doc.dirty) { e.preventDefault(); e.returnValue = ""; } });
boot();
