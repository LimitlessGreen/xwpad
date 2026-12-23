// SPDX-License-Identifier: GPL-2.0-or-later
//! Connection to the diagnostics interface of xwpad (src/core/diag.h): reads JSON lines, writes one command per line.
//! Reconnects every second while xwpad is not running. With --demo a thread generates data in the same format.
use serde::{Deserialize, Serialize};
use std::collections::{HashMap, VecDeque};
use std::io::{BufRead, BufReader, Write};
use std::net::TcpStream;
use std::sync::{Arc, Mutex};
use std::time::{Duration, Instant};

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Radio {
    pub chan: u8,
    pub pairing: bool,
    pub queue: u32,
    pub tx: u64,
    pub txfail: u64,
    pub rx: u64,
    pub rxcrc: u64,
    pub delivery_us: Lat,
    pub air: Air,
}

#[derive(Deserialize, Serialize, Clone, Debug)]
#[serde(default)]
pub struct Air {
    pub busy: i32,
    pub energy: i32,
    pub noise: i32,
    pub igi: i32,
    pub fa: i32,
    pub cca: i32,
    pub tx_cck: i32,
    pub tx_ofdm: i32,
    pub tx_offset_qdb: i32,
    pub therm: i32,
    pub therm_delta: i32,
    pub foreign_fps: f64,
    pub foreign_bps: f64,
    pub retries: u32,
}
impl Default for Air {
    fn default() -> Self {
        Air {
            busy: -1,
            energy: -1,
            noise: -128,
            igi: -1,
            fa: -1,
            cca: -1,
            tx_cck: -1,
            tx_ofdm: -1,
            tx_offset_qdb: 0,
            therm: -1,
            therm_delta: 0,
            foreign_fps: 0.0,
            foreign_bps: 0.0,
            retries: 0,
        }
    }
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Battery {
    pub level: u8,
    pub rechargeable: bool,
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Headset {
    pub state: String,
    pub rate: u32,
    pub ch: u8,
}

#[derive(Deserialize, Serialize, Default, Clone, Copy, Debug)]
#[serde(default)]
pub struct Input {
    pub buttons: u16,
    pub lt: i32,
    pub rt: i32,
    pub lx: i32,
    pub ly: i32,
    pub rx: i32,
    pub ry: i32,
    pub guide: bool,
    pub share: bool,
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Lat {
    pub avg: f64,
    pub max: f64,
    pub last: f64,
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct TxStats {
    pub keepalive: [u64; 3],
    pub data: [u64; 3],
    pub audio: [u64; 3],
    pub dropped: u64,
    pub out_of_order: u64,
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Pad {
    pub snr: [i32; 2],
    pub evm: [i32; 2],
    pub rate: i32,
    pub info: Vec<Option<Info>>,
    pub slot: u8,
    pub id: String,
    pub name: String,
    pub mac: String,
    pub linked: bool,
    pub idle_ms: f64,
    pub rssi: [i32; 2],
    pub powered: bool,
    pub auth: String,
    pub key: bool,
    pub enc: bool,
    pub battery: Option<Battery>,
    pub headset: Headset,
    pub pad: Input,
    pub game_rumble: [u16; 2],
    pub inputs_hz: f64,
    pub frames_hz: f64,
    pub lat_us: Lat,
    pub gap_max_ms: f64,
    pub downq: u32,
    pub redo: u32,
    pub tx: TxStats,
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Info {
    pub announced: bool,
    pub vid: String,
    pub pid: String,
    pub fw: String,
    pub hw: String,
    pub serial: String,
    pub classes: Vec<String>,
    pub interfaces: Vec<String>,
    pub fw_versions: Vec<String>,
    pub commands: Vec<u8>,
    pub audio_formats: String,
    pub caps_in: String,
    pub caps_out: String,
    pub hid_len: u32,
    pub ext: std::collections::BTreeMap<String, String>,
}

#[derive(Deserialize, Serialize, Default, Clone, Debug)]
#[serde(default)]
pub struct Snap {
    pub t: f64,
    pub radio: Radio,
    pub pads: Vec<Pad>,
    pub log: Vec<String>,
}

/// One point of the per-controller history (every 0.25 s)
#[derive(Clone, Copy, Default)]
pub struct Hist {
    pub t: f64,
    pub lat_avg: f64,
    pub lat_max: f64,
    pub gap: f64,
    pub inputs_hz: f64,
    pub frames_hz: f64,
    pub rssi: [i32; 2],
    pub snr: [i32; 2],
}

#[derive(Default)]
pub struct Shared {
    pub connected: bool,
    pub demo: bool,
    pub addr: String,
    pub snap: Option<Snap>,
    pub received: Option<Instant>,
    pub lines_per_s: f64,
    pub log: VecDeque<String>,
    pub hist: HashMap<String, VecDeque<Hist>>,
    pub radio_hist: VecDeque<(f64, f64, f64)>, // time, received and sent frames per second
    last_radio: Option<(f64, u64, u64)>,
    writer: Option<TcpStream>,
    count: u32,
    count_t: Option<Instant>,
}

pub const HIST_S: f64 = 120.0;

impl Shared {
    fn ingest(&mut self, line: &str) -> bool {
        let Ok(s) = serde_json::from_str::<Snap>(line) else { return false };
        let now = Instant::now();
        self.count += 1;
        let ct = *self.count_t.get_or_insert(now);
        if now - ct >= Duration::from_secs(1) {
            self.lines_per_s = self.count as f64 / (now - ct).as_secs_f64();
            self.count = 0;
            self.count_t = Some(now);
        }
        for l in &s.log {
            self.log.push_back(l.clone());
        }
        while self.log.len() > 3000 {
            self.log.pop_front();
        }
        let r = &s.radio;
        match self.last_radio {
            Some((t, rx, tx)) if s.t - t >= 0.5 => {
                let dt = s.t - t;
                self.radio_hist.push_back((
                    s.t,
                    r.rx.saturating_sub(rx) as f64 / dt,
                    r.tx.saturating_sub(tx) as f64 / dt,
                ));
                self.last_radio = Some((s.t, r.rx, r.tx));
            }
            Some((t, ..)) if s.t < t => {
                self.last_radio = None;
                self.radio_hist.clear();
                self.hist.clear();
            } // xwpad was restarted
            None => self.last_radio = Some((s.t, r.rx, r.tx)),
            _ => {}
        }
        while self.radio_hist.front().is_some_and(|x| s.t - x.0 > HIST_S) {
            self.radio_hist.pop_front();
        }
        for p in &s.pads {
            let h = self.hist.entry(p.id.clone()).or_default();
            if h.back().is_none_or(|b| s.t - b.t >= 0.25) {
                h.push_back(Hist {
                    t: s.t,
                    lat_avg: p.lat_us.avg,
                    lat_max: p.lat_us.max,
                    gap: p.gap_max_ms,
                    inputs_hz: p.inputs_hz,
                    frames_hz: p.frames_hz,
                    rssi: p.rssi,
                    snr: p.snr,
                });
            }
            while h.front().is_some_and(|x| s.t - x.t > HIST_S) {
                h.pop_front();
            }
        }
        self.snap = Some(s);
        self.received = Some(now);
        true
    }
}

pub type Link = Arc<Mutex<Shared>>;

pub fn send(link: &Link, cmd: &str) {
    let mut g = link.lock().unwrap();
    if g.demo {
        g.log.push_back(format!("[demo] command: {cmd}"));
        return;
    }
    if let Some(w) = g.writer.as_mut()
        && w.write_all(format!("{cmd}\n").as_bytes()).is_err()
    {
        g.writer = None;
    }
}

pub fn start(addr: String, repaint: impl Fn() + Send + 'static) -> Link {
    let link: Link = Arc::new(Mutex::new(Shared { addr: addr.clone(), ..Default::default() }));
    let l = link.clone();
    std::thread::spawn(move || {
        loop {
            if let Ok(s) = TcpStream::connect_timeout(
                &addr.parse().expect("invalid address"),
                Duration::from_millis(500),
            ) {
                let _ = s.set_nodelay(true);
                {
                    let mut g = l.lock().unwrap();
                    g.connected = true;
                    g.writer = s.try_clone().ok();
                    g.log.push_back(format!("— connected to {addr} —"));
                }
                repaint();
                let mut r = BufReader::new(s);
                let mut line = String::new();
                loop {
                    line.clear();
                    match r.read_line(&mut line) {
                        Ok(0) | Err(_) => break,
                        Ok(_) => {}
                    }
                    if l.lock().unwrap().ingest(&line) {
                        repaint();
                    }
                }
                {
                    let mut g = l.lock().unwrap();
                    g.connected = false;
                    g.writer = None;
                    g.log.push_back("— connection closed —".into());
                }
                repaint();
            }
            std::thread::sleep(Duration::from_secs(1));
        }
    });
    link
}

/// Made-up data in the format of xwpad for `n` controllers, to try the interface without an adapter.
/// From three controllers on, the last one is disconnected.
pub fn demo(n: u8, repaint: impl Fn() + Send + 'static) -> Link {
    let link: Link = Arc::new(Mutex::new(Shared {
        demo: true,
        connected: true,
        addr: "Demo".into(),
        ..Default::default()
    }));
    let l = link.clone();
    std::thread::spawn(move || {
        let t0 = Instant::now();
        let (mut rx, mut tx) = (0u64, 0u64);
        let mut next_log = 0.0;
        loop {
            let t = t0.elapsed().as_secs_f64();
            rx += 2 * 16 / 2;
            tx += 2 * 16 / 2;
            let w = |f: f64, p: f64| (t * f + p).sin();
            let mk = |slot: u8, id: &str, name: &str, ph: f64, streaming: bool| {
                let buttons = [4u16, 5, 6, 7, 8, 12, 2]
                    .iter()
                    .enumerate()
                    .filter(|(i, _)| ((t * 1.3 + ph) as usize + i).is_multiple_of(7))
                    .fold(0, |a, (_, b)| a | 1 << b);
                Pad {
                    snr: [22 + (3.0 * w(0.4, ph)) as i32, 19],
                    evm: [-28, -25],
                    rate: 4,
                    info: vec![
                        Some(Info {
                            announced: true,
                            vid: "045e".into(),
                            pid: "0b12".into(),
                            fw: "5.17.3202.0".into(),
                            hw: "1.0.0.0".into(),
                            serial: "000000000000".into(),
                            classes: vec!["Windows.Xbox.Input.Gamepad".into()],
                            interfaces: vec![
                                "082e402c-07df-45e1-a5ab-a3127af197b5".into(),
                                "b8f31fe7-7386-40e9-a9f8-2f21263acfb7".into(),
                            ],
                            fw_versions: vec!["5.17".into()],
                            commands: vec![0x20, 0x07, 0x09, 0x0a, 0x1e],
                            audio_formats: "".into(),
                            caps_in: "01".into(),
                            caps_out: "06".into(),
                            hid_len: 0,
                            ext: [("4".into(), "00303030".into())].into(),
                        }),
                        if streaming {
                            Some(Info {
                                announced: true,
                                vid: "045e".into(),
                                pid: "02f6".into(),
                                fw: "1.2.24.0".into(),
                                hw: "1.0.0.0".into(),
                                classes: vec!["Windows.Xbox.Input.Headset".into()],
                                audio_formats: "0910".into(),
                                ..Default::default()
                            })
                        } else {
                            None
                        },
                    ],
                    slot,
                    id: id.into(),
                    name: name.into(),
                    mac: format!("02:00:00:00:{}:{}", &id[..2], &id[2..]),
                    linked: n < 3 || slot < n,
                    idle_ms: 4.0 + 4.0 * w(9.0, ph).abs(),
                    rssi: [30 + (4.0 * w(0.3, ph)) as i32, 26 + (3.0 * w(0.21, ph)) as i32],
                    powered: true,
                    auth: "done".into(),
                    key: true,
                    enc: true,
                    battery: Some(Battery { level: 2 + slot % 2, rechargeable: slot == 1 }),
                    headset: if streaming {
                        Headset { state: "streaming".into(), rate: 48000, ch: 2 }
                    } else {
                        Headset { state: "none".into(), rate: 0, ch: 0 }
                    },
                    pad: Input {
                        buttons,
                        lt: (511.0 + 511.0 * w(1.1, ph)) as i32,
                        rt: (511.0 + 511.0 * w(0.7, ph + 1.0)) as i32,
                        lx: (30000.0 * w(1.0, ph)) as i32,
                        ly: (30000.0 * w(1.0, ph + 1.57)) as i32,
                        rx: (20000.0 * w(2.3, ph)) as i32,
                        ry: (12000.0 * w(1.7, ph)) as i32,
                        guide: w(0.2, ph) > 0.95,
                        share: false,
                    },
                    game_rumble: [0, 0],
                    inputs_hz: 124.0 + w(0.5, ph),
                    frames_hz: 250.0 + 2.0 * w(0.4, ph),
                    lat_us: Lat {
                        avg: 85.0 + 10.0 * w(0.3, ph),
                        max: 260.0 + 120.0 * w(0.13, ph).abs(),
                        last: 80.0,
                    },
                    gap_max_ms: 8.2 + 6.0 * (w(0.11, ph) > 0.9) as i32 as f64,
                    downq: 0,
                    redo: 0,
                    tx: TxStats {
                        keepalive: [(t * 100.0) as u64, (t * 0.4) as u64, (t * 2.0) as u64],
                        data: [(t * 3.0) as u64, 1, 4],
                        audio: if streaming {
                            [(t * 125.0) as u64, (t * 0.8) as u64, (t * 6.0) as u64]
                        } else {
                            [0; 3]
                        },
                        dropped: 2,
                        out_of_order: 0,
                    },
                }
            };
            let mut log = vec![];
            if t >= next_log {
                log.push(format!("[{t:.2}] Controller Black (slot 1) audio: 48000 Hz stereo, demo message"));
                next_log = t + 3.0;
            }
            let s = Snap {
                t,
                radio: Radio {
                    delivery_us: Lat { avg: 140.0 + 30.0 * w(0.7, 0.0), max: 900.0, last: 0.0 },
                    chan: 48,
                    pairing: (t as u64 / 10).is_multiple_of(3),
                    queue: (2.0 * w(3.0, 0.0).abs()) as u32,
                    tx,
                    txfail: 0,
                    rx,
                    rxcrc: (t * 3.0) as u64,
                    air: Air {
                        busy: (12.0 + 8.0 * w(0.2, 0.0)) as i32,
                        energy: 4,
                        noise: -92,
                        igi: 30,
                        fa: 40,
                        cca: 300,
                        tx_cck: 34,
                        tx_ofdm: 32,
                        tx_offset_qdb: 0,
                        therm: 30,
                        therm_delta: 6,
                        foreign_fps: 80.0,
                        foreign_bps: 9000.0,
                        retries: 3,
                    },
                },
                pads: (1..=n)
                    .map(|i| {
                        let ph = 2.0 * (i - 1) as f64;
                        match i {
                            1 => mk(1, "a1b2", "Black", ph, true),
                            2 => mk(2, "c3d4", "White", ph, false),
                            _ => mk(i, &format!("e5{i:02x}"), &format!("Controller {i}"), ph, false),
                        }
                    })
                    .collect(),
                log,
            };
            let line = serde_json::to_string(&s).unwrap();
            l.lock().unwrap().ingest(&line);
            repaint();
            std::thread::sleep(Duration::from_millis(16));
        }
    });
    link
}
