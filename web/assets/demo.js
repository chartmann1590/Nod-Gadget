// The gadget on the home page. Nothing is recorded: the questions are examples.
const talks = [
  ['What is still open today?', 'Three things: call the plumber, send Ana the invoice, and pick up your parcel before six.'],
  ['Remind me to water the plants tonight.', 'Done. I will remind you at eight.'],
  ['Is the backup from last night okay?', 'Yes. It finished at 2:14 and every file was checked.'],
];
const $ = (s) => document.querySelector(s);
const screen = $('#screen'), hold = $('#hold'), state = $('#state'), words = $('#words'), again = $('#again');
let turn = 0, timer, held = 0;

const tick = () => { $('#clock').textContent = new Date().toLocaleTimeString([], { hour: 'numeric', minute: '2-digit' }).replace(/\s?[AP]M/i, ''); };
tick();
setInterval(tick, 10000);
$('#date').textContent = new Date().toLocaleDateString('en', { weekday: 'short', month: 'short', day: 'numeric' });

const show = (name) => { screen.dataset.state = name; };
function press() {
  if (screen.dataset.state !== 'home') return;
  held = Date.now();
  show('listen');
}
function release() {
  if (screen.dataset.state !== 'listen') return;
  if (Date.now() - held < 350) { // the real one ignores a short tap, too
    show('home');
    $('#try').textContent = 'Keep it pressed for a moment, then let go.';
    return;
  }
  const [question, answer] = talks[turn++ % talks.length];
  state.textContent = 'Thinking';
  words.textContent = question;
  show('think');
  timer = setTimeout(() => {
    state.textContent = 'Speaking';
    words.textContent = answer;
    show('reply');
    again.focus({ preventScroll: true });
  }, 1700);
}
hold.addEventListener('pointerdown', (e) => { if (e.button === 0) { hold.setPointerCapture(e.pointerId); press(); } });
for (const end of ['pointerup', 'pointercancel']) hold.addEventListener(end, release);
hold.addEventListener('contextmenu', (e) => e.preventDefault());
hold.addEventListener('keydown', (e) => { if ((e.key === ' ' || e.key === 'Enter')) { e.preventDefault(); if (!e.repeat) press(); } });
hold.addEventListener('keyup', (e) => { if (e.key === ' ' || e.key === 'Enter') release(); });
hold.addEventListener('blur', () => { if (screen.dataset.state === 'listen') show('home'); });
again.addEventListener('click', () => { clearTimeout(timer); show('home'); hold.focus({ preventScroll: true }); });
