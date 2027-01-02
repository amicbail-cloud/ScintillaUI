# Makes the in-game menu page from page.html, model.js, menu.js and the MCM's own settings, so the two never differ.
#   python menu/build.py                  writes the page the mod ships
#   python menu/build.py --preview FILE   writes a copy that runs in an ordinary browser
import json, pathlib, re, sys

here = pathlib.Path(__file__).resolve().parent
mcm = here.parent / 'mod/WastelandInstinct/MCM/Config/WastelandInstinct'
view = here.parent / 'mod/WastelandInstinct/PrismaUI_F4/views/WastelandInstinct'
config = json.loads((mcm / 'config.json').read_text(encoding='utf-8'))
defaults = {}
for line in (mcm / 'settings.ini').read_text(encoding='utf-8').splitlines():
    if '=' in line:
        k, v = line.strip().split('=', 1)
        defaults[k] = int(v)
short = {'Dynamic Aiming and Focus': 'Aiming', 'Fluid Movement and Camera': 'Movement', 'Lean Mode': 'Lean',
         'Take Cover': 'Take cover', 'Information': 'Information', 'Head Tracking and Presence': 'Head',
         'Better Third Person Selection': 'Selection', 'One World': 'One world'}
pages, used = [], {}
for page in config['pages']:
    sections, group = [], None
    for item in page['content']:
        if item['type'] == 'section':
            group = {'title': '', 'fields': []}
            sections.append({'title': item['text'], 'groups': [group]})
        elif item['type'] == 'text':
            group['note'] = item['text']
        else:
            key = item['id'].split(':')[0]
            o = item.get('valueOptions', {})
            f = {'key': key, 'name': item['text'].replace(' (%)', ''), 'help': item.get('help', ''), 'def': defaults[key]}
            if item['type'] == 'switcher':
                f['kind'] = 'bool'
            elif item['type'] == 'dropdown':
                f.update(kind='pick', options=o['options'])
            else:
                f.update(kind='range', min=o['min'], max=o['max'], step=o.get('step', 1), unit='%' if '(%)' in item['text'] else '')
            used[key] = f['def']
            group['fields'].append(f)
    sections = [s for s in sections if any(g['fields'] for g in s['groups'])]
    pages.append({'name': short[page['pageDisplayName']], 'sections': sections})

html = (here / 'page.html').read_text(encoding='utf-8').replace('/*SCHEMA*/null', json.dumps({'pages': pages, 'defaults': used}))
for name in ('model.js', 'menu.js'):
    script = (here / name).read_text(encoding='utf-8')
    html = html.replace(f'<script src="{name}"></script>', '<script>\n' + script + '</script>')

if len(sys.argv) > 2 and sys.argv[1] == '--preview':
    out = pathlib.Path(sys.argv[2])
else:
    # For the game. It has no internet to fetch the typeface from, and uses Windows' own. Sizes are written in rem, so the
    # page can set one figure from the screen and have everything laid out at its real size, with nothing magnified.
    link = next(line for line in html.splitlines(True) if line.startswith('<link href="https://fonts.googleapis.com'))
    html = html.replace(link, '')
    html = html.replace('"Barlow Condensed","Arial Narrow",sans-serif', '"Segoe UI",Arial,sans-serif')

    def rem(match):
        value = float(match.group(1))
        return match.group(0) if abs(value) <= 2 else '%grem' % (value / 16)

    def sizes(block):
        # Left alone: the screen widths the layout changes at, and the graph's text, which is in the graph's own units.
        return ''.join(line if line.startswith(('@media', 'svg text')) else re.sub(r'(-?\d*\.?\d+)px', rem, line)
                       for line in block.group(0).splitlines(True))

    html = re.sub(r'<style>.*?</style>', sizes, html, flags=re.S)
    html = html.replace('</style>', 'html{font-size:16px}\n</style>', 1)
    out = view / 'menu.html'
out.write_text(html, encoding='utf-8', newline='\n')
print(len(used), 'settings,', len(html), 'bytes ->', out.name)
