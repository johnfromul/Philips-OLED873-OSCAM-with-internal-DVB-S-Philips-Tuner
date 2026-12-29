#!/usr/bin/env python3
"""Offline regression tests. No ADB, networking, elevated privileges or hardware."""
import hashlib
from pathlib import Path
import shutil
import stat
import subprocess as sp
import tempfile
import unittest
from zipfile import ZipFile

ROOT = Path(__file__).resolve().parents[1]
MODULE = ROOT / 'magisk'
SH = shutil.which('dash') or '/bin/sh'
NOW = 1800000000


class Release(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.work = Path(temp.name)
        self.mod = self.work / 'mod'
        self.state = self.work / 'data/state'
        self.conf = self.work / 'data/conf'
        self.ram = self.work / 'ram'
        self.proc = self.work / 'proc'
        for p in (self.mod, self.state, self.conf, self.ram, self.proc / 'net', self.proc / 'sys/kernel/random'):
            p.mkdir(parents=True)
        for f in MODULE.glob("*.sh"):
            copy = f.read_text().replace('/data/adb/oscam', str(self.work / 'data'))
            copy = copy.replace('/dev/.oscam', str(self.ram / '.oscam')).replace('/proc/', str(self.proc) + '/')
            (self.mod / f.name).write_text(copy)
        self.bootid = self.proc / 'sys/kernel/random/boot_id'
        self.bootid.write_text('current\n')
        self.preamble = r'''
            sync() { :; }
            getprop() { echo mock; }
            date() { echo 1800000000; }
            MODDIR=$PWD/mod
            ORIGIN=test
            . "$MODDIR/common.sh"
            . "$MODDIR/deploy.sh"
        '''

    def shell(self, command, rc=0):
        r = sp.run([SH, '-c', self.preamble + '\n' + command, str(self.mod / 'test')],
                   cwd=self.work, text=True, capture_output=True, timeout=8)
        self.assertEqual(r.returncode, rc, (command, r.stdout, r.stderr))
        return r.stdout

    def test_archive(self):
        with ZipFile(ROOT / 'oscam_tpm171e_magisk_v1.2.zip') as archive:
            self.assertIsNone(archive.testzip())
            entries = archive.namelist()
            self.assertEqual(len(set(entries)), len(entries))
            self.assertEqual(set(entries), {
                'bin/oscam', 'bin/ctl.sh', 'bin/mtal_dvbapi_bridge', 'common.sh', 'customize.sh',
                'deploy.sh', 'module.prop', 'payload.sha256', 'post-fs-data.sh', 'service.sh',
                'conf/oscam.conf', 'conf/oscam.user', 'conf/oscam.dvbapi', 'conf/oscam.server'})
            for entry in entries:
                self.assertEqual(archive.read(entry), (MODULE / entry).read_bytes())
                if entry.startswith(('bin/', 'conf/')):
                    self.assertEqual(archive.read(entry), (ROOT / entry).read_bytes())
                if entry.endswith('.sh'):
                    self.assertNotIn(b'\r', archive.read(entry))
                    sp.run([SH, '-n', MODULE / entry], check=True)
            for entry in ['service.sh', 'post-fs-data.sh', 'bin/oscam', 'bin/mtal_dvbapi_bridge', 'bin/ctl.sh']:
                self.assertEqual((archive.getinfo(entry).external_attr >> 16) & 0o777, 0o755)
            manifest = archive.read('payload.sha256').decode().splitlines()
            hashes = {line.split()[1]: line.split()[0] for line in manifest}
            self.assertEqual(set(hashes), set(entries) - {'payload.sha256', 'customize.sh'})
            for name, digest in hashes.items():
                self.assertEqual(digest, hashlib.sha256(archive.read(name)).hexdigest())
            self.assertIn(b'id=oscam_tpm171e\n', archive.read('module.prop'))
            self.assertIn(b'version=v1.2\nversionCode=3\n', archive.read('module.prop'))
            self.assertNotIn(b'cw=%', archive.read('bin/mtal_dvbapi_bridge'))
            self.assertNotIn(b'reader=%', archive.read('bin/mtal_dvbapi_bridge'))

    def test_migrate_minimal_and_idempotent(self):
        current = self.conf / 'oscam.conf'
        original = (b'[global]\r\nserverip=192.0.2.1\r\n[dvbapi]\r\n# text\r\nlisten_port = 9001\r\n'
                    b'[webif]\r\nserverip=192.0.2.2\r\nhttpallowed = 192.0.2.3\r\n')
        current.write_bytes(original)
        self.shell('migrate_bind')
        self.assertEqual(current.read_bytes(), original.replace(b'[dvbapi]\r\n', b'[dvbapi]\r\nserverip                      = 127.0.0.1\r\n'))
        inode = current.stat().st_ino
        self.shell('migrate_bind')
        self.assertEqual(inode, current.stat().st_ino)
        backup = self.state / 'oscam.conf.pre-v1.2'
        self.assertEqual(backup.read_bytes(), original)
        self.assertEqual(stat.S_IMODE(backup.stat().st_mode), 0o600)
        current.write_text('[dvbapi]\n  SERVERIP=0.0.0.0\nserverip = 192.0.2.4\n[webif]\nhttpport = 8888\n')
        self.shell('migrate_bind')
        self.assertEqual(current.read_text(), '[dvbapi]\nserverip                      = 127.0.0.1\n[webif]\nhttpport = 8888\n')
        self.assertEqual(backup.read_bytes(), original)
        self.assertFalse(list(self.conf.glob('.bind.*')))

    def test_reject_ambiguous_config(self):
        for bad in ['', '[webif]\nhttpport=8888\n', '[dvbapi]\n[dvbapi]\n', '[DVBAPI]\n']:
            path = self.conf / 'oscam.conf'
            path.write_text(bad)
            self.shell('migrate_bind', rc=1)
            self.assertEqual(path.read_text(), bad)
            self.assertFalse((self.state / 'oscam.conf.pre-v1.2').exists())

    def test_template_does_not_trigger_migration(self):
        shutil.copy(MODULE / 'conf/oscam.conf', self.conf)
        self.shell('migrate_bind')
        self.assertFalse((self.state / 'oscam.conf.pre-v1.2').exists())

    def test_two_incomplete_boots(self):
        for i in [1, 2]:
            self.shell('. "$MODDIR/post-fs-data.sh"')
            self.assertEqual((self.mod / 'boot_attempts').read_text().strip(), str(i))
        self.shell('. "$MODDIR/post-fs-data.sh"')
        self.assertTrue((self.mod / 'disable').exists())

    def test_clean_stop_overrides_stale_marker(self):
        for f in ('clean_shutdown', 'session.active', 'unclean_streak'):
            (self.state / f).write_text('2\n')
        self.shell('. "$MODDIR/post-fs-data.sh"')
        for f in ('session.active', 'unclean_streak', 'unclean_reboots.log'):
            self.assertFalse((self.state / f).exists())

    def test_24h_window(self):
        history = self.state / 'unclean_reboots.log'
        history.write_text(''.join(f'{NOW - 86401} expired\n' for _ in range(25)) +
                           f'{NOW + 100} future\n{NOW - 900} recent\n')
        (self.state / 'session.active').write_text('previous 0\n')
        self.shell('. "$MODDIR/post-fs-data.sh"')
        self.assertFalse((self.mod / 'disable').exists())
        self.assertEqual(len(history.read_text().splitlines()), 20)
        (self.state / 'session.active').write_text('previous2 0\n')
        (self.state / 'unclean_streak').write_text('0\n')
        self.shell('. "$MODDIR/post-fs-data.sh"')
        self.assertTrue((self.mod / 'disable').exists())

    def test_streak_without_valid_clock(self):
        (self.state / 'session.active').write_text('previous 0\n')
        (self.state / 'unclean_streak').write_text('2\n')
        self.shell('date() { echo 0; }; . "$MODDIR/post-fs-data.sh"')
        self.assertTrue((self.mod / 'disable').exists())

    def test_health(self):
        self.preamble += '''
            owned_pids() {
                if [ "$1" = "$OSCAM_BIN" ]; then echo 100; else echo 222; fi
            }
        '''
        tcp = self.proc / 'net/tcp'
        lines = ' 0: 0100007F:2329 00000000:0000 0A rest\n 1: 00000000:22B8 00000000:0000 0A rest\n'
        tcp.write_text(lines)
        hb = self.ram / '.oscam_bridge_hb'
        (self.proc / 'uptime').write_text('700.34 1570.00\n')
        for row, expected in [('700 222 1', 0), ('655 222 1', 0), ('654 222 1', 1),
                              ('701 222 1', 1), ('700 222 0', 1), ('700 223 1', 1),
                              ('0700 222 1', 1), ('abc 222 1', 1), ('700 222 1 4', 1), ('', 1)]:
            hb.write_text(row + '\n')
            self.shell('check_health', expected)
        hb.write_text('700 222 1\n')
        for bad in [lines.replace('0100007F', '00000000'), lines.replace(' 0A ', ' 01 '),
                    lines.replace('22B8', '0001'), lines + ' 2: 00000000:2329 00000000:0000 0A rest\n']:
            tcp.write_text(bad)
            self.shell('check_health', 1)
        tcp.write_text(lines)
        (self.proc / 'net/tcp6').write_text(' 2: ' + '0'*32 + ':2329 ' + '0'*32 + ':0000 0A rest\n')
        self.shell('check_health', 1)

    def test_heartbeat_with_suspend(self):
        # Compile the actual writer on the host. A mock clock deliberately returns
        # different monotonic and boot times after each simulated suspend.
        source = (ROOT / 'bridge/mtal_dvbapi_bridge.c').read_text()
        writer = source[source.index('static const char* g_hb_path'):source.index('static void daemonize_early')]
        driver = r'''
            #include <errno.h>
            #include <fcntl.h>
            #include <stdio.h>
            #include <stdlib.h>
            #include <time.h>
            #include <unistd.h>
            #ifndef CLOCK_BOOTTIME
            #define CLOCK_BOOTTIME 77
            #endif
            static long mock_uptime;
            static int g_dvbapi_fd = 1;
            static int mock_time(int clock_id, struct timespec *ts) {
                ts->tv_sec = clock_id == CLOCK_BOOTTIME ? mock_uptime : 100;
                ts->tv_nsec = 0;
                return 0;
            }
            #define clock_gettime mock_time
        ''' + writer + r'''
            int main(int argc, char **argv) {
                g_hb_path = "hb";
                mock_uptime = 100;
                write_heartbeat(1);
                mock_uptime += atol(argv[1]);
                write_heartbeat(0);
                return 0;
            }
        '''
        sp.run(['cc', '-x', 'c', '-', '-o', 'writer'], input=driver, cwd=self.work, text=True, check=True)
        hb = self.work / 'hb'
        for duration in [0, 4, 5, 45, 46, 600, 28800]:
            sp.run(['./writer', str(duration)], check=True, cwd=self.work)
            stamp, pid, connected = hb.read_text().split()
            self.assertEqual(int(stamp), 100 + (duration if duration >= 5 else 0))
            self.assertGreater(int(pid), 1)
            self.assertEqual(connected, '1')
            self.assertEqual(stat.S_IMODE(hb.stat().st_mode), 0o600)
        self.assertFalse((self.work / 'hb.tmp').exists())

    def test_sleep_gap_before_first_check(self):
        # A long suspend between samples must postpone the initial check even
        # when both sampled power states are Awake. Use the actual monitor loop.
        script = (self.mod / 'service.sh').read_text()
        monitor = script[script.index('SOAK=1\n'):]
        self.shell('''
            t=10
            boot_seconds() { echo "$t"; }
            pause_for() { t=$((t+10)); if [ "$t" = 20 ]; then t=620; fi; [ "$t" -lt 700 ] || exit 10; }
            power_state() { echo awake; }
            check_health() { [ "$t" = 680 ] || exit 11; exit 0; }
        ''' + monitor)

    def test_log_rotation(self):
        log = self.work / 'data/guard.log'
        log.write_bytes(b'a' * 65536)
        self.shell('guard_log hello')
        self.assertEqual(log.with_name('guard.log.prev').stat().st_size, 65536)
        self.assertIn('hello', log.read_text())


if __name__ == '__main__':
    unittest.main(verbosity=2)
