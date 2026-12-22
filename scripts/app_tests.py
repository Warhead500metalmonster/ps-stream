# Runs the test build of the app (cmake target ps-stream-test) through a few situations that once went
# wrong, with no PS5: a stand-in on 127.0.0.1 answers instead. Each test gets its own data folder with a
# fake pairing, so nothing reaches a real console or the real settings.
# They mostly wait, so they run at the same time, each with an address of its own for its stand-in.
# Usage: python -I scripts/app_tests.py <ps-stream-test.exe> <work folder>
import ctypes, os, shutil, socket, subprocess, sys, threading, time

exe = os.path.abspath(sys.argv[1])
work = os.path.abspath(sys.argv[2])
KEY = '30' * 16
mine = threading.local()  # .host: this test's own 127.0.0.x
# A crash would otherwise wait on Windows' "stopped working" box. The app inherits this.
ctypes.windll.kernel32.SetErrorMode(0x0001 | 0x0002)  # SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX


def data_dir(name, **settings):
    d = os.path.join(work, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    base = {'autostart_audio': 0, 'auto_wake': 0, 'wifi_opt': 0, 'tune_v': 1, 'tour_seen': 100}
    base.update(settings)
    lines = ['[ps5]', f'host={mine.host}', 'host_id=000000000000', f'regist_key={KEY}', f'morning={KEY}', '[settings]']
    lines += [f'{k}={v}' for k, v in base.items()]
    with open(os.path.join(d, 'config.ini'), 'w', newline='\r\n') as f:
        f.write('\n'.join(lines) + '\n')
    return d


def run(d, seconds, *args, until=None, **env):
    # Ends when the app does, after `seconds`, or a moment after the log says `until`
    full = dict(os.environ, PSSTREAM_TEST_DIR=d, PSSTREAM_TEST_MANY='1', **env)
    p = subprocess.Popen([exe, *args], env=full)
    end = time.monotonic() + seconds
    while p.poll() is None and time.monotonic() < end:
        time.sleep(0.5)
        if until and os.path.exists(os.path.join(d, 'log.txt')):
            with open(os.path.join(d, 'log.txt'), encoding='utf-8', errors='replace') as f:
                if until in f.read():
                    time.sleep(1)
                    break
    if p.poll() is None:
        p.kill()
        p.wait()
    time.sleep(0.5)
    with open(os.path.join(d, 'log.txt'), encoding='utf-8', errors='replace') as f:
        return f.read()


class FakePS5:
    """Answers every Remote Play session request with "in use", as a PS5 busy with another app does."""

    def __init__(self, hang=0, script=None):
        # Take this many session requests and never answer them, so those attempts run for seconds and a
        # test hook can act on a live session without racing the "in use" answer
        self.hang = hang
        # Or one answer per request, 'hang' or 'in use', and "in use" after the list runs out
        self.script = script or []
        self.held = []
        self.server = socket.socket()
        self.server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.server.bind((mine.host, 9295))
        self.server.listen(8)
        self.server.settimeout(0.5)
        self.requests = 0
        self.stop = False
        self.thread = threading.Thread(target=self.serve, daemon=True)
        self.thread.start()

    def serve(self):
        while not self.stop:
            try:
                c, _ = self.server.accept()
            except socket.timeout:
                continue
            c.settimeout(2)
            data = b''
            try:
                while b'\r\n\r\n' not in data:
                    chunk = c.recv(4096)
                    if not chunk:
                        break
                    data += chunk
                if data:
                    self.requests += 1
                    step = self.script[self.requests - 1] if self.requests <= len(self.script) else ''
                    if self.requests <= self.hang or step == 'hang':
                        self.held.append(c)
                        continue
                    c.sendall(b'HTTP/1.1 403 Forbidden\r\nRP-Application-Reason: 80108b10\r\nContent-Length: 0\r\n\r\n')
            except OSError:
                pass
            c.close()

    def close(self):
        self.stop = True
        self.thread.join()
        for c in self.held:
            c.close()
        self.server.close()


def test_crash():
    d = data_dir('crash')
    log = run(d, 30, PSSTREAM_TEST_CRASH='1')
    dumps = os.listdir(os.path.join(d, 'eski loglar')) if os.path.isdir(os.path.join(d, 'eski loglar')) else []
    sizes = [os.path.getsize(os.path.join(d, 'eski loglar', n)) for n in dumps if n.endswith('.dmp')]
    ok = 'Crash: code 0xc0000005' in log and 'Crash dump written' in log and sizes and min(sizes) > 10000
    return ok, f'log line {"Crash dump written" in log}, dumps {sizes}'


def test_in_use_retried():
    # With "Auto reconnect" off, 1.3.14 gave up on the first "in use" and turned everything off
    fake = FakePS5()
    try:
        d = data_dir('in-use', autostart_audio=1, reconnect=0)
        log = run(d, 15)
    finally:
        fake.close()
    tries = log.count('Connection attempt failed (Remote Play on Console is already in use)')
    gave_up = 'not trying again' in log
    return tries >= 4 and not gave_up, f'{fake.requests} requests, {tries} retries logged, gave up {gave_up}'


def test_drop_retried():
    # With "Auto reconnect" off, 1.3.15 stopped at once when a connection dropped mid-game
    fake = FakePS5(hang=1)
    try:
        d = data_dir('drop', autostart_audio=1, reconnect=0)
        log = run(d, 80, until='not trying again', PSSTREAM_TEST_DROP='1')
    finally:
        fake.close()
    dropped = 'trying again for 60 s although auto reconnect is off' in log
    lines = log.splitlines()
    at = [i for i, l in enumerate(lines) if 'trying again for 60 s' in l]
    after = lines[at[0]:] if at else []
    tries = sum('Connection attempt failed' in l for l in after)
    gave_up = [l for l in after if 'not trying again' in l]
    stamp = lambda l: int(l[0:2]) * 3600 + int(l[3:5]) * 60 + int(l[6:8])
    waited = stamp(gave_up[0]) - stamp(after[0]) if gave_up else 0
    ok = dropped and tries >= 10 and gave_up and 55 <= waited <= 80
    return ok, f'drop logged {dropped}, {tries} retries, gave up after {waited} s'


def test_hidden_video_lightened():
    # 1.3.17 kept a hidden 720p connection although the sound broke up and fell a second behind
    fake = FakePS5(hang=1000)
    try:
        d = data_dir('hide', autostart_audio=1, autostart_video=1)
        log = run(d, 15, PSSTREAM_TEST_HIDE_DROPS='1')
    finally:
        fake.close()
    lines = log.splitlines()
    at = [i for i, l in enumerate(lines) if 'connecting again with sound only' in l]
    hidden = 'Video hidden, the connection stays' in log
    after = lines[at[0]:] if at else []
    light = any('Session started' in l and 'video off' in l for l in after)
    return bool(at) and hidden and light, f'hidden {hidden}, lightened {bool(at)}, sound-only start after {light}'


def test_loop_restarted():
    # A frame loss loop that stays a minute although a fresh picture was asked for gets a new connection
    fake = FakePS5(hang=1000)
    try:
        d = data_dir('loop', autostart_audio=1, autostart_video=1)
        log = run(d, 15, PSSTREAM_TEST_LOOP_RESTART='1')
    finally:
        fake.close()
    lines = log.splitlines()
    loops = sum('Frame loss loop: 3 frames missing' in l and 'fresh picture' in l for l in lines)
    at = [i for i, l in enumerate(lines) if 'although fresh pictures were asked for, connecting again' in l]
    again = any('Session started' in l and 'video on' in l for l in lines[at[0]:]) if at else False
    return loops >= 2 and len(at) == 1 and again, f'{loops} loop windows, restarts {len(at)}, new video connection after {again}'


def test_no_answer_retried_fast():
    # A request with no answer between "in use" answers is the PS5 letting go too, and is asked again in 1 s
    fake = FakePS5(script=['in use', 'hang'])
    try:
        d = data_dir('no-answer', autostart_audio=1)
        log = run(d, 15)
    finally:
        fake.close()
    fast = 'Connection attempt failed (Unknown Session Request Error), 2 in a row, next in 1000 ms' in log
    return fast, f'{fake.requests} requests, quick retry after no answer {fast}'


def test_wifi_other_network():
    # This PC joining another Wi-Fi network is told apart from a channel move, and cleared on coming back
    d = data_dir('wifi-switch')
    log = run(d, 15, PSSTREAM_TEST_WIFI_SWITCH='1')
    moved = 'The router moved its Wi-Fi from channel 5 to 4 just now' in log
    joined = "joined another network than the PS5's, on channel 1" in log
    flagged = '[wifi switch] other network flagged 1' in log
    back = "back on the PS5's network" in log and '[wifi switch] flag after coming back 0' in log
    return moved and joined and flagged and back, f'channel move {moved}, other network {joined}, flagged {flagged}, cleared {back}'



def test_dualsense():
    # A made-up DualSense gets the triggers and vibration the PS5 sends: once with its sound device, as on a
    # cable, and once without, as on Bluetooth. SDL's dummy driver keeps it silent.
    detail, good = [], True
    for name, device in (('cable', 'System audio output device'), ('bluetooth', 'none such')):
        log = run(data_dir(f'dualsense-{name}', gamepad=1), 30, '--dualsense-test', SDL_AUDIODRIVER='dummy', PSSTREAM_TEST_HAPTICS=device)
        right, wrong = log.count('[dualsense]') and log.count(': ok'), log.count(': WRONG')
        as_meant = ('haptics device yes' if name == 'cable' else 'haptics device no') in log
        good = good and '[dualsense] done' in log and not wrong and as_meant
        detail.append(f'{name} {right} right, {wrong} wrong')
    return good, ', '.join(detail)


TESTS = (test_crash, test_in_use_retried, test_drop_retried, test_hidden_video_lightened, test_loop_restarted,
             test_no_answer_retried_fast, test_wifi_other_network, test_dualsense)


def one(at, test):
    mine.host = f'127.0.0.{at + 2}'
    try:
        ok, detail = test()
    except Exception as e:
        ok, detail = False, repr(e)
    print(f'{"ok  " if ok else "FAIL"} {test.__name__}: {detail}\n', end='', flush=True)
    results.append(bool(ok))


results = []
threads = [threading.Thread(target=one, args=x) for x in enumerate(TESTS)]
for t in threads:
    t.start()
    time.sleep(0.3)
for t in threads:
    t.join()
sys.exit(0 if len(results) == len(TESTS) and all(results) else 1)
