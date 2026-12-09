#!/usr/bin/env python3
"""Irrigation Dashboard home station for a Raspberry Pi.

What it does
  * Keeps one row of weather per day: rain (inches), high and low (deg F),
    plus soil moisture (% by volume) for any probes you name after a zone.
  * Gets those readings from any mix of:
      - a tipping-bucket rain gauge wired to a GPIO pin,
      - a DS18B20 waterproof thermometer on the 1-Wire pin,
      - an Ecowitt gateway or console ("Customized" upload, Ecowitt protocol),
      - an Ambient Weather or other station that can send to a custom
        server in the Weather Underground format.
  * Serves the Irrigation Dashboard and the readings file on your home
    network, so http://<pi-name>.local:8080/ opens the dashboard and it pulls
    the readings by itself. The readings file is /readings.csv.

Only the Python standard library is required. gpiozero (already on Raspberry
Pi OS) is used for the rain gauge if you turn it on in config.json.

Run:  python3 pi/station.py            (from the Irrigation-Dashboard folder)
Test without hardware:  python3 pi/station.py --demo
"""
import csv, glob, io, json, os, sys, threading, time
from datetime import datetime, timedelta
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler
from urllib.parse import urlparse, parse_qs

HERE = os.path.dirname(os.path.abspath(__file__))
APP = os.path.dirname(HERE)  # the dashboard files live one folder up
CONFIG = os.path.join(HERE, 'config.json')
DEFAULTS = {
    "port": 8080,
    "rain_gpio": None,          # BCM pin number of the rain gauge reed switch, e.g. 6
    "inches_per_tip": 0.011,    # most hobby gauges: 0.2794 mm (0.011 in) per tip; check yours
    "ds18b20": False,           # True if a DS18B20 thermometer is wired to 1-Wire
    "read_every_min": 5,
    "soil_zones": {},           # Ecowitt soil channel -> zone name, e.g. {"1": "Front lawn"}
    "passkey": "",              # if set, station uploads must carry this PASSKEY or ID
    "keep_days": 400,
}
# Files the dashboard needs. Nothing else in the folder is served.
SERVE = {'/': 'index.html', '/index.html': 'index.html', '/manifest.webmanifest': 'manifest.webmanifest',
         '/sw.js': 'sw.js', '/icon-180.png': 'icon-180.png', '/icon-192.png': 'icon-192.png', '/icon-512.png': 'icon-512.png'}
TYPES = {'.html': 'text/html; charset=utf-8', '.webmanifest': 'application/manifest+json',
         '.js': 'text/javascript', '.png': 'image/png'}


def load_config(path=CONFIG):
    cfg = dict(DEFAULTS)
    if os.path.exists(path):
        with open(path) as f:
            cfg.update(json.load(f))
    return cfg


class Store:
    """Daily readings kept in pi/data/days.json (local time on the Pi)."""

    def __init__(self, path, keep_days=400):
        self.path, self.keep, self.lock = path, keep_days, threading.Lock()
        self.days = {}
        if os.path.exists(path):
            try:
                with open(path) as f:
                    self.days = json.load(f)
            except (OSError, ValueError):
                self.days = {}

    def _day(self, when=None):
        d = (when or datetime.now()).strftime('%Y-%m-%d')
        return self.days.setdefault(d, {})

    def temp(self, f, when=None):
        if f is None or not -60 <= f <= 130:
            return
        with self.lock:
            o = self._day(when)
            o['tx'] = f if o.get('tx') is None else max(o['tx'], f)
            o['tn'] = f if o.get('tn') is None else min(o['tn'], f)
            self._save()

    def tip(self, inches, when=None):
        with self.lock:
            o = self._day(when)
            o['tips'] = round(o.get('tips', 0) + inches, 3)
            self._save()

    def gauge_alive(self, when=None):
        """The gauge is running today, so a day with no tips is a dry day (0.00), not a missing one."""
        with self.lock:
            o = self._day(when)
            if 'tips' not in o:
                o['tips'] = 0
                self._save()

    def station_rain(self, daily_in, when=None):
        """Station 'daily rain' counts up from midnight, so keep the largest value seen."""
        if daily_in is None or not 0 <= daily_in <= 15:
            return
        with self.lock:
            o = self._day(when)
            o['sr'] = max(o.get('sr', 0), daily_in)
            self._save()

    def soil(self, zone, vwc, when=None):
        if not zone or vwc is None or not 0 <= vwc <= 60:
            return
        with self.lock:
            self._day(when).setdefault('soil', {})[zone] = vwc
            self._save()

    def _save(self):
        cut = (datetime.now() - timedelta(days=self.keep)).strftime('%Y-%m-%d')
        for d in [d for d in self.days if d < cut]:
            del self.days[d]
        os.makedirs(os.path.dirname(self.path), exist_ok=True)
        tmp = self.path + '.tmp'
        with open(tmp, 'w') as f:
            json.dump(self.days, f)
        os.replace(tmp, self.path)

    def csv(self):
        out = io.StringIO()
        w = csv.writer(out, lineterminator='\n')
        w.writerow(['date', 'rain_in', 'tmax_f', 'tmin_f', 'zone', 'soil_vwc'])
        with self.lock:
            for d in sorted(self.days):
                o = self.days[d]
                rain = o['sr'] if 'sr' in o else o.get('tips')
                fmt = lambda x, n=1: '' if x is None else f'{x:.{n}f}'
                if rain is not None or o.get('tx') is not None:
                    # blank rain = no gauge reading that day; the dashboard then keeps the weather service
                    w.writerow([d, fmt(rain, 2), fmt(o.get('tx')), fmt(o.get('tn')), '', ''])
                for zone, v in sorted(o.get('soil', {}).items()):
                    w.writerow([d, '', '', '', zone, fmt(v)])
        return out.getvalue()


def num(q, k):
    try:
        v = float(q[k][0])
        return v if v == v else None
    except (KeyError, ValueError, IndexError):
        return None


def ingest(store, cfg, q):
    """Readings from a station upload (Ecowitt or Weather Underground style fields)."""
    key = cfg.get('passkey')
    if key and key not in (q.get('PASSKEY', [''])[0], q.get('ID', [''])[0], q.get('stationtype', [''])[0]):
        return False
    store.temp(num(q, 'tempf'))
    store.station_rain(num(q, 'dailyrainin'))
    for ch, zone in cfg.get('soil_zones', {}).items():
        store.soil(zone, num(q, f'soilmoisture{ch}'))
    return True


def make_handler(store, cfg):
    class H(BaseHTTPRequestHandler):
        server_version = 'IrrigationStation/1'

        def log_message(self, *a):
            pass

        def _send(self, code, body, ctype='text/plain; charset=utf-8'):
            b = body if isinstance(body, bytes) else body.encode()
            self.send_response(code)
            self.send_header('Content-Type', ctype)
            self.send_header('Content-Length', str(len(b)))
            self.send_header('Cache-Control', 'no-store')
            self.send_header('Access-Control-Allow-Origin', '*')
            self.end_headers()
            if self.command != 'HEAD':
                self.wfile.write(b)

        def _upload(self, q):
            ok = ingest(store, cfg, q)
            self._send(200 if ok else 403, 'success\n' if ok else 'wrong passkey\n')

        def do_HEAD(self):
            self.do_GET()

        def do_GET(self):
            u = urlparse(self.path)
            q = parse_qs(u.query)
            if u.path == '/readings.csv':
                return self._send(200, store.csv(), 'text/csv; charset=utf-8')
            if 'tempf' in q or 'dailyrainin' in q:  # Weather Underground / Ambient custom server
                return self._upload(q)
            f = SERVE.get(u.path)
            if f and os.path.exists(os.path.join(APP, f)):
                with open(os.path.join(APP, f), 'rb') as fh:
                    return self._send(200, fh.read(), TYPES.get(os.path.splitext(f)[1], 'application/octet-stream'))
            self._send(404, 'not found\n')

        def do_POST(self):  # Ecowitt "Customized" upload sends a form POST
            n = min(int(self.headers.get('Content-Length') or 0), 65536)
            body = self.rfile.read(n).decode('utf-8', 'replace')
            q = parse_qs(body)
            q.update(parse_qs(urlparse(self.path).query))
            self._upload(q)
    return H


def start_gauge(store, cfg):
    pin = cfg.get('rain_gpio')
    if pin is None:
        return None
    try:
        from gpiozero import Button
    except ImportError:
        print('gpiozero is not installed, so the rain gauge is off. Run: sudo apt install python3-gpiozero')
        return None
    b = Button(int(pin), pull_up=True, bounce_time=0.05)
    b.when_pressed = lambda: store.tip(float(cfg['inches_per_tip']))

    def alive():
        while True:
            store.gauge_alive()
            time.sleep(600)
    threading.Thread(target=alive, daemon=True).start()
    print(f'Rain gauge on GPIO {pin}, {cfg["inches_per_tip"]} in per tip.')
    return b


def read_ds18b20():
    for dev in glob.glob('/sys/bus/w1/devices/28-*/w1_slave'):
        try:
            with open(dev) as f:
                t = f.read()
            if 'YES' in t and 't=' in t:
                return int(t.rsplit('t=', 1)[1]) / 1000 * 1.8 + 32
        except (OSError, ValueError):
            pass
    return None


def thermometer_loop(store, cfg):
    while True:
        store.temp(read_ds18b20())
        time.sleep(max(1, float(cfg['read_every_min'])) * 60)


def demo(store):
    """Two weeks of made-up readings, to try the dashboard without hardware."""
    import random
    random.seed(4)
    now = datetime.now()
    for i in range(14, -1, -1):
        d = now - timedelta(days=i)
        store.temp(random.uniform(55, 68), d)
        store.temp(random.uniform(78, 95), d)
        store.station_rain(round(random.uniform(.05, 1.2), 2) if random.random() < .3 else 0, d)
    print('Demo readings added. Delete pi/data/days.json to clear them.')


def main():
    cfg = load_config()
    store = Store(os.path.join(HERE, 'data', 'days.json'), int(cfg['keep_days']))
    if '--demo' in sys.argv:
        demo(store)
    gauge = start_gauge(store, cfg)  # keep a reference so the pin stays watched
    if cfg.get('ds18b20'):
        threading.Thread(target=thermometer_loop, args=(store, cfg), daemon=True).start()
        print('Reading the DS18B20 thermometer every', cfg['read_every_min'], 'minutes.')
    srv = ThreadingHTTPServer(('0.0.0.0', int(cfg['port'])), make_handler(store, cfg))
    print(f'Open http://{os.uname().nodename}.local:{cfg["port"]}/ on a phone or computer on this network.')
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        pass
    del gauge


if __name__ == '__main__':
    main()
