// The dateline reads today's date.
document.getElementById("today").textContent = new Date().toLocaleDateString("en-US", { weekday: "long", month: "long", day: "numeric", year: "numeric" });

// ---- The demo: a small working Paper ----------------------------------
// Made-up publications and text, as in Paper's own tests.
const articles = [
  { feed: "The Margin", when: "40 min", title: "Why the best measure is a little shorter than you think", body: [
    "A line of text has a rhythm, and the eye keeps it only as long as the line lets it. Somewhere past seventy characters the return sweep starts to miss, and the reader lands on the wrong line more often than anyone admits.",
    "The usual advice is sixty-six characters, and it is good advice. But a reading column on a wide screen is rarely set alone. There is a list beside it, a margin, a window edge, and each of them pulls at the eye a little.",
    "So the measure that feels right in a mockup often reads long in use. Take off a few characters and the column seems to breathe; the paragraph turns into something you can hold in one look.",
    "It is not a rule so much as a habit worth keeping: set the measure, read a long article at it for a week, and then shorten it once. Most people never want it back.",
    "The same goes for leading. Shorter lines can take a touch less of it, and the page gets calmer rather than tighter.",
    "Screens make this harder than paper ever did. A window can be any width, and a column that stretches with it soon runs past the point where the eye is comfortable.",
    "The answer most readers settle on is a column with a limit: it grows with the window up to a point, then stops and lets the margins take the rest.",
    "That limit is worth setting in characters rather than pixels, so it holds when the text grows. A reader who turns the size up should get the same comfortable line, only larger.",
  ] },
  { feed: "Low Orbit", when: "2 h", title: "What a cubesat sees on its first morning", body: [
    "A cubesat the size of a loaf of bread wakes up thirty minutes after deployment, unfolds its antennas, and starts listening for the ground.",
    "The first contact is a few bytes of telemetry: battery voltage, temperature, and the reassurance that it is still spinning the right way. Nobody in the room says much until the numbers settle.",
    "Most of the drama in a small mission is in those first passes. A ground station has about ten minutes each time the satellite flies over, and the team spends the gaps between them guessing.",
    "By the third day the guessing stops. The spacecraft has a routine, and so does the team: a pass, a log, a cup of something, the next pass.",
    "It is a quiet kind of triumph, a box in the sky that does what it was asked, every ninety minutes, until it doesn't need to.",
    "The data comes down in small pieces, a few kilobytes a pass, and is stitched together on the ground into pictures, readings and long columns of numbers.",
    "Somewhere in the second week someone prints the first image and pins it to the wall. It is grainy and slightly crooked, and it is the best picture anyone in the room has ever seen.",
  ] },
  { feed: "Slow Kitchen", when: "5 h", title: "A loaf for people who forget about their dough", body: [
    "Dough left alone does most of its own work. The flour takes up the water, the yeast wakes slowly in the cool of the kitchen, and by morning the bowl holds something that rises.",
    "This loaf asks for four minutes of work and a day of patience. Mix flour, water, salt and a pinch of yeast in the evening, cover it, and go to bed.",
    "In the morning, fold it a few times on a floured counter, let it sit while the oven heats, and bake it in a hot pot with the lid on for the first half hour.",
    "It forgives almost everything: a cold kitchen, a late start, an hour or two of being forgotten. That is rather the point.",
    "Slice it once it has cooled, if you can wait that long. Most people can't.",
    "Once the loaf is familiar, it takes changes well: a handful of seeds, a little rye in place of some of the white flour, a longer rest in the fridge for a sourer crumb.",
    "The one thing it won't forgive is a cool oven. Heat the pot properly, for half an hour at least, and the crust will crackle as it cools on the counter.",
  ] },
  { feed: "Field Notes", when: "Yesterday", title: "Notes on compost, again", body: [
    "The heap is too wet. It is always too wet. More cardboard, fewer coffee grounds, and a turn every week or so, and it will forgive me by spring.",
    "A good heap smells of a forest floor, not of the bin. When it smells of the bin, it wants air and something brown.",
    "I keep a bag of torn cardboard by the back door for exactly this. Every bucket of peelings gets a handful on top, and the heap stays in balance without much thought.",
    "By March the bottom of the pile is dark and crumbly, and the beds get a thick layer of it before anything goes in.",
    "The worms arrive on their own, which still feels like a small miracle. Lift a corner of the heap in summer and they are everywhere, doing the real work.",
    "Next year I want a second bay, so one heap can rest while the other fills. That is the plan every year, and every year the first heap is too wet.",
  ] },
  { feed: "The Margin", when: "Monday", title: "A quiet case for old-style figures", body: [
    "Lining figures stand to attention. Old-style figures sit in the sentence like lowercase letters, rising and falling with it, so a year like 1927 reads as part of the line rather than a shout in the middle of it.",
    "They are wrong for tables, where digits need to line up, and right for nearly everything else: dates in running text, page numbers, the odd quantity in a recipe.",
    "Most good text faces carry both. The trick is remembering to ask for the quieter set.",
    "Once you notice them, a paragraph with lining figures looks oddly loud.",
    "The difference is small on a single number and large across a page. A long article full of dates and quantities reads more evenly when the figures keep to the rhythm of the words.",
    "Small capitals work the same way for abbreviations. NASA and BBC set in full capitals shout from the middle of a sentence; in small capitals they take their place quietly.",
  ] },
].map((a, i) => ({ ...a, unread: i !== 3, starred: i === 2 }));

const demo = document.getElementById("demo");
const rows = document.getElementById("rows");
const body = document.getElementById("rBody");
const status = document.getElementById("status");
let at = -1;

function say(text) { status.textContent = text; }

function drawList() {
  rows.innerHTML = articles.map((a, i) => `
    <div class="row${i === at ? " on" : ""}${a.unread ? "" : " read"}" data-i="${i}">
      <div class="meta"><span>${a.feed}</span><span>${a.starred ? '<span class="star" aria-label="Starred">★</span> ' : ""}${a.when}</span></div>
      <div class="t">${a.title}</div>
    </div>`).join("");
  const unread = articles.filter(a => a.unread).length;
  document.getElementById("listCount").textContent = `${unread} unread`;
  document.getElementById("unreadCount").textContent = unread;
  document.getElementById("starCount").textContent = articles.filter(a => a.starred).length;
}

function open(i) {
  at = (i + articles.length) % articles.length;
  const a = articles[at];
  a.unread = false;
  document.getElementById("rFeed").textContent = a.feed;
  document.getElementById("rMeta").textContent = a.when;
  document.getElementById("rTitle").textContent = a.title;
  body.innerHTML = a.body.map(p => `<p>${p}</p>`).join("");
  body.scrollTop = 0;
  drawList();
}

const smooth = matchMedia("(prefers-reduced-motion: reduce)").matches ? "auto" : "smooth";
const actions = {
  next() { open(at + 1); say(articles[at].title); },
  prev() { open(at - 1); say(articles[at].title); },
  star() { const a = articles[at]; a.starred = !a.starred; drawList(); say(a.starred ? "Starred" : "Unstarred"); },
  read() { const a = articles[at]; a.unread = !a.unread; drawList(); say(a.unread ? "Marked as unread" : "Marked as read"); },
  // A: everything read at once; Z puts back exactly those, for a few seconds.
  all() {
    const marked = articles.filter(a => a.unread);
    if (!marked.length) { say("Nothing left unread"); return; }
    marked.forEach(a => { a.unread = false; });
    undo = marked;
    undoButton.disabled = false;
    clearTimeout(undoTimer);
    undoTimer = setTimeout(() => { undo = []; undoButton.disabled = true; }, 8000);
    drawList();
    say(`${marked.length} marked as read. Z to undo.`);
  },
  undo() {
    if (!undo.length) return;
    undo.forEach(a => { a.unread = true; });
    say(`${undo.length} marked as unread again`);
    undo = [];
    undoButton.disabled = true;
    clearTimeout(undoTimer);
    drawList();
  },
  // Space: a page down in the article, then the next unread, as in Paper.
  page() {
    if (body.scrollTop + body.clientHeight < body.scrollHeight - 4) {
      body.scrollBy({ top: body.clientHeight * 0.85, behavior: smooth });
      return;
    }
    const after = articles.findIndex((a, i) => i > at && a.unread);
    const any = after >= 0 ? after : articles.findIndex(a => a.unread);
    if (any < 0) { say("Nothing left unread"); return; }
    open(any); say(articles[at].title);
  },
};
const keys = { j: "next", k: "prev", " ": "page", s: "star", m: "read", a: "all", z: "undo" };
const undoButton = document.querySelector('.controls [data-act="undo"]');
let undo = [], undoTimer = 0;

// Keys belong to the demo only while it has focus.
demo.addEventListener("keydown", (e) => {
  if (e.metaKey || e.ctrlKey || e.altKey) return;
  if (e.key === "Escape") { demo.blur(); return; }
  const act = keys[e.key.toLowerCase()];
  if (!act) return;
  e.preventDefault();
  actions[act]();
  const button = document.querySelector(`.controls [data-act="${act}"]`);
  button.classList.add("down"); setTimeout(() => button.classList.remove("down"), 130);
});
demo.addEventListener("focus", () => { demo.classList.add("active"); say("Keys on: J, K, Space, S, M, A, Z. Esc to leave."); });
demo.addEventListener("blur", () => { demo.classList.remove("active"); say(""); });
rows.addEventListener("click", (e) => { const r = e.target.closest(".row"); if (r) { open(+r.dataset.i); demo.focus({ preventScroll: true }); } });
document.querySelectorAll(".controls button").forEach(b => b.addEventListener("click", () => actions[b.dataset.act]()));
open(0);

// ---- The theme switcher, for the demo alone ----------------------------
// background, sources, text, muted text, accent, selection, rules
const themes = {
  "Paper dark":       ["#121214", "#0e0e10", "#ececef", "#a1a1ab", "#ffd60a", "#2a2a30", "#27272d"],
  "Paper light":      ["#f3f4f7", "#e8eaf0", "#2c2f3a", "#585d6b", "#2456c9", "#d9dde7", "#d5d9e2"],
  "Tokyo Night":      ["#1a1b26", "#16161e", "#c0caf5", "#9aa5ce", "#7aa2f7", "#2f3549", "#292e42"],
  "Catppuccin":       ["#1e1e2e", "#181825", "#cdd6f4", "#a6adc8", "#cba6f7", "#3b3d52", "#313244"],
  "Gruvbox":          ["#282828", "#1d2021", "#ebdbb2", "#bdae93", "#fabd2f", "#45403d", "#3c3836"],
  "Nord":             ["#2e3440", "#292e39", "#eceff4", "#c0c8d6", "#88c0d0", "#434c5e", "#3b4252"],
  "Rosé Pine Dawn":   ["#faf4ed", "#f2e9e1", "#575279", "#625e7f", "#a24f68", "#e6ddd8", "#e4ddd6"],
  "Catppuccin Latte": ["#eff1f5", "#e6e9ef", "#4c4f69", "#565970", "#1a5ae0", "#d6dae3", "#dce0e8"],
};
const props = ["--bg", "--side", "--fg", "--muted", "--accent", "--sel", "--line"];
const picker = document.querySelector(".themes");
for (const [name, c] of Object.entries(themes)) {
  const b = document.createElement("button");
  b.type = "button"; b.dataset.name = name; b.setAttribute("aria-pressed", "false");
  b.innerHTML = `<i style="background:linear-gradient(135deg, ${c[0]} 50%, ${c[4]} 50%)"></i>${name}`;
  b.addEventListener("click", () => wear(name));
  picker.appendChild(b);
}
function wear(name) {
  themes[name].forEach((c, i) => demo.style.setProperty(props[i], c));
  picker.querySelectorAll("button").forEach(b => b.setAttribute("aria-pressed", String(b.dataset.name === name)));
}
wear("Paper dark");

// ---- Install tabs ------------------------------------------------------
const tabs = [...document.querySelectorAll('[role="tab"]')];
function select(tab) {
  for (const t of tabs) {
    const on = t === tab;
    t.setAttribute("aria-selected", String(on));
    t.tabIndex = on ? 0 : -1;
    document.getElementById(t.getAttribute("aria-controls")).hidden = !on;
  }
}
tabs.forEach((t, i) => {
  t.addEventListener("click", () => select(t));
  t.addEventListener("keydown", (e) => {
    const step = { ArrowRight: 1, ArrowLeft: -1 }[e.key];
    if (!step) return;
    const next = tabs[(i + step + tabs.length) % tabs.length];
    select(next); next.focus();
  });
});

// ---- Copy buttons: the command alone, and say whether it worked --------
document.querySelectorAll(".cmd button").forEach((button) => {
  const text = button.parentElement.querySelector("pre").textContent;
  button.setAttribute("aria-label", "Copy command");
  button.addEventListener("click", async () => {
    let copied = false;
    try { await navigator.clipboard.writeText(text); copied = true; } catch {}
    if (!copied) {
      // No clipboard access: select the command so Ctrl+C copies it.
      const range = document.createRange();
      range.selectNodeContents(button.parentElement.querySelector("pre"));
      getSelection().removeAllRanges(); getSelection().addRange(range);
    }
    button.textContent = copied ? "Copied" : "Press Ctrl+C";
    say(copied ? "Command copied" : "Command selected; press Ctrl+C to copy it");
    clearTimeout(button.timer);
    button.timer = setTimeout(() => { button.textContent = "Copy"; }, 1800);
  });
});
