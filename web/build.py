"""Builds the website: python web/build.py OUT [FIRMWARE_DIR VERSION]

Needs the "markdown" package. FIRMWARE_DIR holds the .bin files of a release;
without it, the install page says that there is no version yet.
"""
import html, json, re, shutil, subprocess, sys
from pathlib import Path

import markdown

WEB = Path(__file__).parent
ROOT = WEB.parent
BASE = '/Nod-Gadget/'
SITE = 'https://chartmann1590.github.io' + BASE
REPO = 'https://github.com/chartmann1590/Nod-Gadget'
INDEXNOW = '6f0c1d7be2a94f5c8b3e7a1d9c204e58'  # public by design, see indexnow.org

out = Path(sys.argv[1])
firmware, version = (Path(sys.argv[2]), sys.argv[3]) if len(sys.argv) > 3 else (None, '')


def md(text):
    """HTML and the list of its second-level headings."""
    m = markdown.Markdown(extensions=['tables', 'fenced_code', 'toc', 'sane_lists'])
    # It also does not know ``` inside a list, only code that is indented further.
    text = re.sub(r'^( {2,3})```\w*\n(.*?)^\1```$', lambda c: re.sub(rf'^{c[1]}', ' ' * 8, c[2], flags=re.M).rstrip(), text, flags=re.M | re.S)
    # Python-Markdown wants four spaces inside lists where GitHub takes three.
    body = m.convert(re.sub(r'^( {2,3})(?=\S)', '    ', text, flags=re.M))
    body = re.sub(r'(<table>.*?</table>)', r'<div class="scroll">\1</div>', body, flags=re.S)
    body = re.sub(r'(href=")/(?!/)', rf'\1{BASE}', body)
    top = [t for h in m.toc_tokens for t in ([h] if h['level'] == 2 else h['children'])]
    return body, toc([(t['id'], t['name']) for t in top])


def toc(entries):
    return '<ol>' + ''.join(f'<li><a href="#{i}">{n}</a></li>' for i, n in entries) + '</ol>'


def front(text):
    head, body = text.split('---\n', 1)
    return dict(line.split(': ', 1) for line in head.strip().splitlines()), body


def script(data):
    return '<script type="application/ld+json">' + json.dumps(data, ensure_ascii=False).replace('<', '\\u003c') + '</script>'


def changed(*files):
    r = subprocess.run(['git', 'log', '-1', '--format=%cs', '--', *map(str, files)], cwd=ROOT, capture_output=True, text=True)
    return r.stdout.strip()


# Questions: "# group", "## question", with " *" for those on the home page too.
def questions():
    groups = []
    for part in re.split(r'^# ', (WEB / 'pages/faq.md').read_text('utf-8'), flags=re.M)[1:]:
        name, rest = part.split('\n', 1)
        items = []
        for q in re.split(r'^## ', rest, flags=re.M)[1:]:
            title, answer = q.split('\n', 1)
            items.append((title.removesuffix(' *'), md(answer.strip())[0], title.endswith(' *')))
        groups.append((name, items))
    return groups


def details(items):
    return ''.join(f'<details><summary>{html.escape(q)}</summary><div>{a}</div></details>' for q, a, _ in items)


FAQ = questions()
SLUG = lambda s: re.sub(r'[^a-z0-9]+', '-', s.lower()).strip('-')


def page(path, meta, body, name=None, data=(), index=True, pink=False):
    url = SITE + path
    crumbs = ''
    if name:
        crumbs = f'<nav class="crumbs" aria-label="Breadcrumb"><a href="{BASE}">Nod Gadget</a> / <span aria-current="page">{name}</span></nav>'
        data = [*data, {'@context': 'https://schema.org', '@type': 'BreadcrumbList', 'itemListElement': [
            {'@type': 'ListItem', 'position': 1, 'name': 'Nod Gadget', 'item': SITE},
            {'@type': 'ListItem', 'position': 2, 'name': name, 'item': url}]}]
    for key, value in {'{crumbs}': crumbs, '{base}': BASE, '{repo}': REPO, '{version}': version}.items():
        body = body.replace(key, value)
    title, about = html.escape(meta['title']), html.escape(meta['description'])
    link = lambda to, text: f'<a href="{BASE}{to}"{" aria-current=page" if to == path else ""}>{text}</a>'
    text = f'''<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>{title}</title>
<meta name="description" content="{about}">
<meta name="robots" content="{'index,follow,max-image-preview:large' if index else 'noindex'}">
{f'<link rel="canonical" href="{url}">' if index else ''}
<meta name="theme-color" content="{'#f472b6' if pink else '#0b0b10'}">
<meta property="og:type" content="website">
<meta property="og:site_name" content="Nod Gadget">
<meta property="og:title" content="{title}">
<meta property="og:description" content="{about}">
<meta property="og:url" content="{url}">
<meta property="og:image" content="{SITE}assets/share.png">
<meta property="og:image:width" content="1200">
<meta property="og:image:height" content="630">
<meta property="og:image:alt" content="Hold. Talk. Let go. The Nod Gadget, a round pocket voice remote for Nod.">
<meta name="twitter:card" content="summary_large_image">
<link rel="icon" href="{BASE}assets/icon.svg" type="image/svg+xml">
<link rel="icon" href="{BASE}assets/icon-192.png" type="image/png" sizes="192x192">
<link rel="apple-touch-icon" href="{BASE}assets/icon-192.png">
<link rel="preload" href="{BASE}assets/unbounded.woff2" as="font" type="font/woff2" crossorigin>
<link rel="preload" href="{BASE}assets/figtree.woff2" as="font" type="font/woff2" crossorigin>
<link rel="stylesheet" href="{BASE}assets/site.css">
{''.join(map(script, data))}
</head>
<body{' class="on-pink"' if pink else ''}>
<a class="skip" href="#main">Skip to the content</a>
<header class="top"><div class="wrap">
<a class="brand" href="{BASE}"><img src="{BASE}assets/icon.svg" alt="" width="32" height="32">Nod Gadget</a>
<nav aria-label="Main">{link('tutorials/', 'Tutorials')}{link('guide/', 'Guide')}{link('install/', 'Install')}{link('faq/', 'FAQ')}<a href="{REPO}">GitHub</a></nav>
</div></header>
<main id="main">
{body}
</main>
<footer><div class="wrap">
<div><p><strong>Nod Gadget</strong></p><p>An independent project. Not affiliated with n8n, who make Nod, or Waveshare, who make the display.</p></div>
<div><strong>Use it</strong><ul><li>{link('tutorials/', 'Tutorials')}</li><li>{link('guide/', 'Setup guide')}</li><li>{link('install/', 'Install the firmware')}</li><li>{link('faq/', 'FAQ')}</li></ul></div>
<div><strong>About</strong><ul><li><a href="{REPO}">Source on GitHub</a></li><li>{link('privacy/', 'Privacy policy')}</li><li>{link('terms/', 'Terms of use')}</li></ul></div>
</div></footer>
</body>
</html>
'''
    left = re.findall(r'\{[a-z_]+\}', text)
    assert not left, f'{path}: not filled in: {left}'
    target = out / path / 'index.html' if not path.endswith('.html') else out / path
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(text, 'utf-8', newline='\n')


def text_page(path, name, meta, source, before='', after=''):
    body, contents = md(source)
    assert '```' not in body and '<code>sh\n' not in body, f'{path}: a command is not shown as code'
    page(path, meta, f'''<div class="wrap page">{{crumbs}}<h1>{meta['heading']}</h1><p class="lead">{meta['lead']}</p>{before}
<div class="columns"><nav class="toc" aria-label="On this page"><strong>On this page</strong>{contents}</nav><article class="prose">{body}{after}</article></div></div>''', name)


shutil.rmtree(out, ignore_errors=True)
shutil.copytree(WEB / 'assets', out / 'assets')

meta, body = front((WEB / 'pages/index.html').read_text('utf-8'))
short = [i for _, items in FAQ for i in items if i[2]]
page('', meta, body.replace('{faq_short}', details(short)), pink=True, data=[
    {'@context': 'https://schema.org', '@type': 'WebSite', 'name': 'Nod Gadget', 'url': SITE},
    {'@context': 'https://schema.org', '@type': 'SoftwareApplication', 'name': 'Nod Gadget', 'url': SITE,
     'description': meta['description'], 'image': SITE + 'assets/share.png', 'applicationCategory': 'UtilitiesApplication',
     'operatingSystem': 'ESP32-S3, Android, iOS', 'offers': {'@type': 'Offer', 'price': '0', 'priceCurrency': 'USD'},
     'license': REPO + '/blob/main/LICENSE', 'author': {'@type': 'Person', 'name': 'chartmann1590', 'url': 'https://github.com/chartmann1590'}, 'sameAs': REPO}])

meta, body = front((WEB / 'pages/faq.html').read_text('utf-8'))
page('faq/', meta, body.replace('{toc}', toc([*((SLUG(g), g) for g, _ in FAQ), ('ask', 'Ask something else')])).replace(
    '{faq_all}', ''.join(f'<h2 id="{SLUG(g)}">{g}</h2><div>{details(items)}</div>' for g, items in FAQ)), 'FAQ', data=[
    {'@context': 'https://schema.org', '@type': 'FAQPage', 'mainEntity': [
        {'@type': 'Question', 'name': q, 'acceptedAnswer': {'@type': 'Answer', 'text': a.replace(f'href="{BASE}', f'href="{SITE}')}}
        for _, items in FAQ for q, a, _ in items]}])

meta, body = front((WEB / 'pages/install.html').read_text('utf-8'))
drop = 'unreleased' if firmware else 'released'
page('install/', meta, re.sub(rf'<!-- {drop} -->.*?<!-- /{drop} -->', '', body, flags=re.S), 'Install')
if firmware:
    manifest = json.loads((WEB / 'firmware-manifest.json').read_text('utf-8').replace('VERSION', version))
    (out / 'install/firmware').mkdir()
    for part in manifest['builds'][0]['parts']:
        shutil.copy(firmware / Path(part['path']).name, out / 'install' / part['path'])
    (out / 'install/manifest.json').write_text(json.dumps(manifest), 'utf-8')

# The guide is docs/SETUP.md, without its title and list of contents.
guide = (ROOT / 'docs/SETUP.md').read_text('utf-8')
guide = guide.split('\n', 1)[1]
guide = re.sub(r'\A.*?(?=^Prefer to have it done)', '', guide, flags=re.M | re.S)
guide = guide.replace('(AI-SETUP-PROMPT.md)', f'({REPO}/blob/main/docs/AI-SETUP-PROMPT.md)').replace('(../', f'({REPO}/blob/main/')
text_page('guide/', 'Guide', {
    'title': 'Set up Nod Gadget: the step-by-step guide',
    'description': 'Connect a round ESP32-S3 display to your self-hosted Nod: a web address, the Nod add-on, firmware from your browser, pairing, and the phone app.',
    'heading': 'Set up your gadget',
    'lead': 'From a bare board to talking to your own Nod. No programming needed.'}, guide)

# The tutorials, in order. Their pictures come from tools/tutorial_art.py.
TUTORIALS = ['what-you-need', 'address', 'add-on', 'firmware', 'connect', 'use', 'help']


def picture(name, alt, lazy=True):
    return f'<img class="art" src="{BASE}assets/tutorials/{name}.webp" alt="{html.escape(alt)}" width="1200" height="675"{" loading=lazy" if lazy else ""}>'


parts = [(slug, *front((WEB / f'pages/tutorials/{slug}.md').read_text('utf-8'))) for slug in TUTORIALS]
for i, (slug, meta, body) in enumerate(parts):
    body = re.sub(r'!\[(.*?)\]\((\w+)\)', lambda m: picture(m[2], m[1]), body)
    after = f'<p class="next"><a class="button" href="{BASE}tutorials/{parts[i + 1][0]}/">Next: {parts[i + 1][1]["name"]}</a></p>' if i + 1 < len(parts) else ''
    text_page(f'tutorials/{slug}/', meta['name'], meta, body, picture(meta['picture'], meta['alt'], lazy=False), after)
page('tutorials/', {
    'title': 'Nod Gadget tutorials: set up and use it, with pictures',
    'description': 'Seven short tutorials with pictures: what to buy, an address for Nod, the add-on, the firmware, pairing, daily use, and fixing problems.'},
    '<div class="wrap page">{crumbs}<h1>Tutorials</h1><p class="lead">Short, with pictures, and in the order you need them. The first five take you from a bare display to talking to your Nod.</p><ol class="tutorials">'
    + ''.join(f'<li><a href="{BASE}tutorials/{slug}/">{picture(m["picture"], "", lazy=i > 1)}<strong>{m["name"]}</strong></a><p>{m["lead"]}</p></li>' for i, (slug, m, _) in enumerate(parts))
    + '</ol></div>', 'Tutorials')

for path, name in [('privacy', 'Privacy policy'), ('privacy-play', 'Privacy policy for Google Play'), ('terms', 'Terms of use')]:
    meta, body = front((WEB / f'pages/{path}.md').read_text('utf-8'))
    text_page(path + '/', name, meta, body)

meta, body = front((WEB / 'pages/404.html').read_text('utf-8'))
page('404.html', meta, body, index=False)

sources = {'': ['web/pages/index.html', 'web/pages/faq.md'], 'guide/': ['docs/SETUP.md'], 'install/': ['web/pages/install.html'],
           'faq/': ['web/pages/faq.md'], 'privacy/': ['web/pages/privacy.md'], 'terms/': ['web/pages/terms.md'],
           'privacy-play/': ['web/pages/privacy-play.md'], 'tutorials/': ['web/pages/tutorials'],
           **{f'tutorials/{slug}/': [f'web/pages/tutorials/{slug}.md'] for slug in TUTORIALS}}
rows = ''
for path, files in sources.items():
    day = changed(*files)
    rows += f'<url><loc>{SITE}{path}</loc>{f"<lastmod>{day}</lastmod>" if day else ""}</url>\n'
(out / 'sitemap.xml').write_text(f'<?xml version="1.0" encoding="UTF-8"?>\n<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">\n{rows}</urlset>\n', 'utf-8')
(out / f'{INDEXNOW}.txt').write_text(INDEXNOW, 'utf-8')

# Every link inside the site must lead somewhere.
pages = {p: p.read_text('utf-8') for p in out.rglob('*.html')}
for p, text in pages.items():
    for ref in re.findall(r'(?:href|src)="([^"]+)"', text):
        if ref.startswith(BASE) or ref.startswith('#'):
            name, _, anchor = ref.removeprefix(BASE).partition('#')
            target = p if ref.startswith('#') else out / name
            target = target / 'index.html' if target.is_dir() else target
            assert target.exists(), f'{p}: {ref} does not exist'
            assert not anchor or f'id="{anchor}"' in pages[target], f'{p}: {ref} has no such place'
print(f'{len(pages)} pages, firmware {version or "not released"}')
