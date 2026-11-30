# alciproxy

An HTTP proxy that brings today's web, `https:` pages included, to the web
browser of Alci's desktop and to other old browsers. It runs on a modern
computer, Windows, Linux or macOS, at home or on a server elsewhere. The
old PC asks it for pages over plain HTTP; the proxy fetches them, with
the encryption the old PC cannot afford, and sends them back made for an
8088:

- scripts, style sheets, frames and the site's other machinery removed;
- only the page's text when the site marks it (`<main>`, `<article>`),
  without its menus (`--full` keeps whole pages);
- text in plain ASCII (accented letters without their accents, quotes
  and dashes made simple);
- at most about 40 KB, what the browser keeps;
- links longer than the browser's 100 characters replaced by short ones
  (`/l/12`) that lead to the same place;
- pictures, when Pillow is installed: for the desktop's browser each
  picture becomes a link, `[picture: ...]`, which opens it in a window of
  its own, drawn by the proxy for that screen (black and white, dithered,
  at most 320 pixels wide; about 4 KB on CGA, 9 KB on VGA); for other
  browsers, GIF files of 320 pixels and 16 colours.

One file, `alciproxy.py`, nothing to install but Python 3.7 or later.

## Windows

1. Install Python from python.org (tick "Add python.exe to PATH").
2. Optional, for pictures: in a command prompt, `py -m pip install pillow`.
3. Start it: `py alciproxy.py` in the folder with the file, or a double
   click on it. The first time Windows asks whether to let it through the
   firewall: allow it on private networks.
4. It prints the computer's address; that is the one for Alci.

To start it at every login, put a shortcut to `alciproxy.py` in the
Startup folder (Win+R, `shell:startup`).

## Linux

```
python3 alciproxy.py
```

Pillow, optional: `sudo apt install python3-pil` (Debian, Ubuntu,
Raspberry Pi OS) or `pip install pillow`. To start it with the computer,
a systemd unit, `/etc/systemd/system/alciproxy.service`:

```
[Unit]
Description=alciproxy for old browsers
After=network-online.target

[Service]
ExecStart=/usr/bin/python3 /opt/alciproxy/alciproxy.py --quiet
Restart=on-failure
DynamicUser=yes

[Install]
WantedBy=multi-user.target
```

then `sudo systemctl enable --now alciproxy`. A Raspberry Pi left on is
enough for it.

## In Alci

In `/etc/www.cfg`, with the address the proxy printed:

```
proxy=192.168.1.10:8080
home=http://192.168.1.10:8080/
```

`proxy=` sends every page through it; `home=` opens its own page, with a
search box (DuckDuckGo's light page; `--search` changes it) and an address
box. Without `proxy=`, the proxy can also be the reader that only
`https:` pages go through:

```
reader=http://192.168.1.10:8080/read.php?a=
```

Other old browsers: set the same address and port as their HTTP proxy.
They must send `https:` addresses to it as they are (`GET https://...`):
browsers that open a tunnel to the site (`CONNECT`) and do the encryption
themselves are not served.

## On a server on the Internet

By default it answers only the local networks (10.x, 172.16-31.x,
192.168.x and the computer itself). On a server elsewhere, give it the
address of your home connection, or anyone could use it to reach any
site in your name:

```
python3 alciproxy.py --allow 203.0.113.7
```

Between the old PC and the server the pages travel unencrypted, as all
plain HTTP does: do not type passwords for important accounts through
it. If the server is behind NAT and the short links do not work, give
the name the old PC uses for it: `--name myserver.example.org`.

## Options

`python3 alciproxy.py --help` lists them: port, who may use it, page and
link lengths, picture size and colours, search page, user agent, time-out.
