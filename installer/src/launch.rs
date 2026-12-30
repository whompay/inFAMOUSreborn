//! Starting an installed game (`installer/launch.txt`) and its settings (`settings.ini`). No GUI code here;
//! `src/bin/infamous-launch.rs` draws the pages.

use crate::sdk::{self, Kit};
use std::collections::BTreeMap;
use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

fn resolve(root: &Path, p: &str) -> PathBuf {
    let pb = PathBuf::from(p);
    if pb.is_absolute() {
        pb
    } else {
        p.split('/')
            .filter(|s| !s.is_empty())
            .fold(root.to_path_buf(), |a, s| a.join(s))
    }
}

pub struct Launch {
    pub root: PathBuf,
    pub exe: PathBuf,
    pub cwd: PathBuf,
    args: Vec<PathBuf>,
    env: Vec<(String, String)>,
    out: Option<String>,
    err: Option<String>,
    /// `--settings-only`: Play just saves and returns to the calling script.
    pub settings_only: bool,
}

impl Launch {
    /// The install in `root` (`installer/launch.txt`).
    pub fn load(root: &Path) -> Result<Self, String> {
        let root = root.to_path_buf();
        let cfg = root.join("installer").join("launch.txt");
        let txt = std::fs::read_to_string(&cfg)
            .map_err(|_| "The game has not been built yet. Install it first.".to_string())?;
        let (mut exe, mut cwd, mut out, mut err) = (None, None, None, None);
        let mut args = Vec::new();
        let mut env = Vec::new();
        for line in txt.lines() {
            let line = line.trim_end();
            if line.starts_with('#') || line.is_empty() {
                continue;
            }
            let Some((k, v)) = line.split_once('=') else {
                continue;
            };
            match k {
                "exe" => exe = Some(resolve(&root, v)),
                "cwd" => cwd = Some(resolve(&root, v)),
                "arg" => args.push(resolve(&root, v)),
                "stdout" => out = Some(v.to_string()),
                "stderr" => err = Some(v.to_string()),
                "env" => {
                    if let Some((a, b)) = v.split_once('=') {
                        env.push((a.to_string(), b.to_string()));
                    }
                }
                _ => {}
            }
        }
        let exe = exe.ok_or("launch.txt names no game executable")?;
        let cwd = cwd.unwrap_or_else(|| root.clone());
        Ok(Self {
            root,
            exe,
            cwd,
            args,
            env,
            out,
            err,
            settings_only: false,
        })
    }

    /// `--settings-only --cwd <dir> --exe <exe>` (dev scripts).
    pub fn from_args(args: &[String]) -> Result<Self, String> {
        let get = |name: &str| {
            args.iter()
                .position(|a| a == name)
                .and_then(|i| args.get(i + 1))
                .map(|v| PathBuf::from(v.trim_end_matches(['\\', '/'])))
        };
        let cwd = match get("--cwd") {
            Some(d) => d,
            None => std::env::current_dir().map_err(|e| e.to_string())?,
        };
        let exe = get("--exe").unwrap_or_default();
        let root = std::env::current_exe()
            .ok()
            .and_then(|p| p.parent().map(Path::to_path_buf))
            .unwrap_or_else(|| cwd.clone());
        Ok(Self {
            root,
            exe,
            cwd,
            args: Vec::new(),
            env: Vec::new(),
            out: None,
            err: None,
            settings_only: true,
        })
    }

    /// Where the exe-feature cache goes: the installer folder of an install, else next to the game's settings.
    pub fn cache_path(&self) -> PathBuf {
        if self.settings_only {
            self.cwd.join("launcher-features.txt")
        } else {
            self.root.join("installer").join("launcher-features.txt")
        }
    }

    pub fn env_value(&self, key: &str) -> Option<String> {
        self.env
            .iter()
            .rev()
            .find(|(k, _)| k == key)
            .map(|(_, v)| v.clone())
            .or_else(|| std::env::var(key).ok())
    }

    /// `settings.ini` lives in the game's working folder (the in-game menu writes it there too).
    pub fn settings_path(&self) -> PathBuf {
        self.cwd.join("settings.ini")
    }

    pub fn start(&self) -> Result<(), String> {
        if !self.exe.is_file() {
            return Err(format!(
                "{} is missing. Use Repair to build the game again.",
                self.exe.display()
            ));
        }
        let mut c = Command::new(&self.exe);
        c.args(&self.args)
            .current_dir(&self.cwd)
            .envs(self.env.iter().cloned())
            .stdin(Stdio::null());
        // The previous run's log is kept as <name>.prev.log (play.err.prev.log): a player who hits a problem
        // usually restarts the game before sending the log, and File::create would have emptied it.
        let open = |name: &Option<String>| -> Stdio {
            match name
                .as_deref()
                .map(|n| resolve(&self.cwd, n))
                .and_then(|p| {
                    if p.is_file() {
                        let prev = p.with_extension("prev.log");
                        let _ = std::fs::remove_file(&prev);
                        let _ = std::fs::rename(&p, &prev);
                    }
                    std::fs::File::create(p).ok()
                }) {
                Some(f) => Stdio::from(f),
                None => Stdio::null(),
            }
        };
        c.stdout(open(&self.out)).stderr(open(&self.err));
        #[cfg(windows)]
        {
            use std::os::windows::process::CommandExt;
            c.creation_flags(0x0800_0000); // CREATE_NO_WINDOW
        }
        c.spawn()
            .map_err(|e| format!("Could not start {}: {e}", self.exe.display()))?;
        Ok(())
    }
}

// ---- the settings (same table as the in-game menu: ps3recomp/libs/video/rsx_ui_overlay.c) -----

pub struct Row {
    pub key: &'static str,
    pub label: &'static str,
    /// Tooltip.
    pub hint: &'static str,
    pub vals: &'static [&'static str],
    pub names: &'static [&'static str],
    /// Shown when neither settings.ini nor the launcher sets the key (menu_init's built-in default).
    pub fallback: usize,
}

const DISPLAY: &[Row] = &[
    Row {
        key: "FULLSCREEN",
        label: "Display Mode",
        hint: "Also switchable in game with F11.",
        vals: &["0", "1"],
        names: &["Windowed", "Fullscreen"],
        fallback: 1,
    },
    Row {
        key: "RES_SCALE",
        label: "Resolution",
        hint: "Output size of the picture.",
        vals: &["1", "1.5", "2", "2.5", "3"],
        names: &["720p", "1080p", "1440p", "1800p", "2160p (4K)"],
        fallback: 0,
    },
    Row {
        key: "PRESENT_VSYNC",
        label: "V-Sync",
        hint: "Synchronise frames with the monitor's refresh rate.",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
    Row {
        key: "BACK_BUFFERS",
        label: "Buffering",
        hint: "Double can be a little more responsive with V-Sync on; triple is usually smoother.",
        vals: &["3", "2"],
        names: &["Triple", "Double"],
        fallback: 0,
    },
    Row {
        key: "UI_FPS_CAP",
        label: "Frame Rate Limit",
        hint: "Upper limit for the frame rate.",
        vals: &[
            "0", "240", "200", "180", "165", "144", "120", "100", "90", "82", "72", "60", "50",
            "45", "40", "30",
        ],
        names: &[
            "Off", "240 FPS", "200 FPS", "180 FPS", "165 FPS", "144 FPS", "120 FPS", "100 FPS",
            "90 FPS", "82 FPS", "72 FPS", "60 FPS", "50 FPS", "45 FPS", "40 FPS", "30 FPS",
        ],
        fallback: 0,
    },
    Row {
        key: "LOW_LATENCY",
        label: "Low Latency",
        hint: "Starts each frame as late as possible, so the picture follows the controller sooner. \
               The Reflex choices need an NVIDIA card; on others they work like On.",
        vals: &["0", "1", "2", "3"],
        names: &["Off", "On", "On + NVIDIA Reflex", "On + Reflex Boost"],
        fallback: 0,
    },
    Row {
        key: "MEM_FULL",
        label: "Graphics Memory",
        hint: "As Needed takes memory when a scene needs it; the first time in a heavy place that can stutter for a moment. Reserved takes enough for the heaviest places at once.",
        vals: &["0", "1"],
        names: &["As Needed", "Reserved"],
        fallback: 0,
    },
];

const UPSCALER_BOTH: Row = Row {
    key: "UPSCALER",
    label: "Upscaling",
    hint: "NVIDIA DLSS needs an RTX graphics card; AMD FSR works on any modern graphics card.",
    vals: &[
        "off",
        "dlaa",
        "dlss_quality",
        "dlss_balanced",
        "dlss_performance",
        "fsr_native",
        "fsr_quality",
        "fsr_balanced",
        "fsr_performance",
        "fsr1_ultra",
        "fsr1_quality",
        "fsr1_balanced",
        "fsr1_performance",
    ],
    names: &[
        "Off",
        "NVIDIA DLAA",
        "DLSS Quality",
        "DLSS Balanced",
        "DLSS Performance",
        "FSR Native AA",
        "FSR Quality",
        "FSR Balanced",
        "FSR Performance",
        "FSR 1.0 Ultra Quality",
        "FSR 1.0 Quality",
        "FSR 1.0 Balanced",
        "FSR 1.0 Performance",
    ],
    fallback: 0,
};
const UPSCALER_DLSS: Row = Row {
    key: "UPSCALER",
    label: "Upscaling",
    hint: "NVIDIA DLSS needs an RTX graphics card.",
    vals: &[
        "off",
        "dlaa",
        "dlss_quality",
        "dlss_balanced",
        "dlss_performance",
        "fsr1_ultra",
        "fsr1_quality",
        "fsr1_balanced",
        "fsr1_performance",
    ],
    names: &[
        "Off",
        "NVIDIA DLAA",
        "DLSS Quality",
        "DLSS Balanced",
        "DLSS Performance",
        "FSR 1.0 Ultra Quality",
        "FSR 1.0 Quality",
        "FSR 1.0 Balanced",
        "FSR 1.0 Performance",
    ],
    fallback: 0,
};
const UPSCALER_FSR: Row = Row {
    key: "UPSCALER",
    label: "Upscaling",
    hint: "AMD FidelityFX Super Resolution.",
    vals: &[
        "off",
        "fsr_native",
        "fsr_quality",
        "fsr_balanced",
        "fsr_performance",
        "fsr1_ultra",
        "fsr1_quality",
        "fsr1_balanced",
        "fsr1_performance",
    ],
    names: &[
        "Off",
        "FSR Native AA",
        "FSR Quality",
        "FSR Balanced",
        "FSR Performance",
        "FSR 1.0 Ultra Quality",
        "FSR 1.0 Quality",
        "FSR 1.0 Balanced",
        "FSR 1.0 Performance",
    ],
    fallback: 0,
};
/// FSR 1.0 is built in: it needs no SDK.
const UPSCALER_FSR1: Row = Row {
    key: "UPSCALER",
    label: "Upscaling",
    hint: "AMD FSR 1.0 works on any graphics card. DLSS and FSR 3 rows appear in a build made with those SDKs.",
    vals: &["off","fsr1_ultra","fsr1_quality","fsr1_balanced","fsr1_performance",],
    names: &["Off","FSR 1.0 Ultra Quality","FSR 1.0 Quality","FSR 1.0 Balanced","FSR 1.0 Performance",],
    fallback: 0,
};
const QUALITY: &[Row] = &[
    Row {
        key: "SHADOWS",
        label: "Shadows",
        hint: "Off puts everything in full light. Only for comparing or very weak graphics cards.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
    Row {
        key: "SHADOW_RES",
        label: "Shadow Quality",
        hint: "Finer shadows: thin things like power lines keep theirs. Costs graphics card time.",
        vals: &["1024", "2048", "4096"],
        names: &["Original", "High", "Very High"],
        fallback: 0,
    },
    Row {
        key: "SHADOW_DIST",
        label: "Shadow Distance",
        hint: "Sharper shadows reach further out. The nearer ones get coarser by the same factor, so raise Shadow Quality too. Costs CPU time.",
        vals: &["1", "1.5", "2", "3"],
        names: &["Original", "1.5x", "2x", "3x"],
        fallback: 0,
    },
    Row {
        key: "DIST_BLUR",
        label: "Distance Blur",
        hint: "No Haze keeps the far blur but not the glow it puts around nearer things. Off shows the distance sharp, objects popping in too.",
        vals: &["game", "nohaze", "off"],
        names: &["Original", "No Haze", "Off"],
        fallback: 0,
    },
    Row {
        key: "TEX_ANISO",
        label: "Texture Filter",
        hint: "Sharper ground and walls seen at a flat angle.",
        vals: &["-1", "0", "4", "8", "16"],
        names: &["Game Default", "Bilinear", "Anisotropic 4x", "Anisotropic 8x", "Anisotropic 16x"],
        fallback: 0,
    },
    Row {
        key: "TEX_MIPS",
        label: "Mipmaps",
        hint: "Off = distant surfaces shimmer. Only for comparing.",
        vals: &["1", "0"],
        names: &["On", "Off"],
        fallback: 0,
    },
    Row {
        key: "LOD_CLASS_SCALE",
        label: "Detail Distance",
        hint: "How far away things keep their full detail, within the city blocks loaded in detail (see Detailed City Blocks). Costs CPU time.",
        vals: &["1", "1.25", "1.5", "2", "2.5", "3"],
        names: &["Original", "1.25x", "1.5x (default)", "2x", "2.5x", "3x"],
        fallback: 2,
    },
    Row {
        key: "BLOCK_SLOTS",
        label: "Detailed City Blocks",
        hint: "How many city blocks around you are loaded in full. The others are blurry stand-ins. Best with Detail Distance 2x or more. Costs CPU time, most of all high up.",
        vals: &["8", "10", "12", "16"],
        names: &["8 (original)", "10", "12", "16"],
        fallback: 0,
    },
    Row {
        key: "MAP_ICONS",
        label: "Map Icons",
        hint: "The symbols on the map and minimap. Redrawn: sharper above 720p, the same look.",
        vals: &["1", "0"],
        names: &["Redrawn", "Original"],
        fallback: 0,
    },
    Row {
        key: "HIDE_LAST",
        label: "Skip Covered Scenery",
        hint: "Scenery that stands fully behind buildings is not drawn. Saves CPU time.",
        vals: &["1", "0"],
        names: &["On", "Off (original)"],
        fallback: 0,
    },
    Row {
        key: "LOD_SHADOW_ORIG",
        label: "Detail Distance in Shadows",
        hint: "Same as Picture: shadows are cast by the detailed models as far out as you see them. Costs CPU time.",
        vals: &["1", "0"],
        names: &["Original", "Same as Picture"],
        fallback: 0,
    },
    Row {
        key: "CAR_PARK_SCALE",
        label: "Parked Car Distance",
        hint: "How far away parked cars appear and vanish.",
        vals: &["1", "1.5", "2", "3"],
        names: &["Original", "1.5x", "2x", "3x"],
        fallback: 0,
    },
    Row {
        key: "ANIM_LOD",
        label: "Crowd Animation",
        hint: "Every 2nd Frame: simple characters move at half the frame rate. Saves CPU time.",
        vals: &["0", "1"],
        names: &["Every Frame", "Every 2nd Frame"],
        fallback: 0,
    },
    Row {
        key: "ADAPT_LOD",
        label: "Dynamic Detail",
        hint: "Brings the detail distance down towards the original while the game runs below 60 FPS.",
        vals: &["0", "1"],
        names: &["Off", "Below 60 FPS"],
        fallback: 0,
    },
];

const CONTROLS: &[Row] = &[
    Row {
        key: "KBM_GLYPHS",
        label: "Button Prompts",
        hint: "Automatic follows whichever device you used last.",
        vals: &["1", "0", "2"],
        names: &["Automatic", "Controller", "Keyboard & Mouse"],
        fallback: 0,
    },
    Row {
        key: "PAD_ICONS",
        label: "Controller Icons",
        hint: "The look of the controller buttons. Automatic follows the controller in use. Drawn for this version, not official icons. Button mods are prioritized.",
        vals: &["auto", "original", "ds3", "ds4", "ds5", "x360", "xone", "xser", "swpro"],
        names: &[
            "Automatic",
            "Original (PS3)",
            "DualShock 3",
            "DualShock 4",
            "DualSense",
            "Xbox 360",
            "Xbox One",
            "Xbox Series",
            "Switch Pro",
        ],
        fallback: 0,
    },
    Row {
        key: "PAD_CROSS",
        label: "Black Cross Behind Buttons",
        hint: "The faint black cross behind the four buttons while you play. Always shown with the Original (PS3) icons.",
        vals: &["0", "1"],
        names: &["Hidden", "Shown (original)"],
        fallback: 0,
    },
    Row {
        key: "PAD_MOUSE_SPEED",
        label: "Mouse Speed",
        hint: "",
        vals: &["900", "650", "450", "325", "225"],
        names: &["1 (Slow)", "2", "3", "4", "5 (Fast)"],
        fallback: 2,
    },
    Row {
        key: "PAD_DZ_RIGHT",
        label: "Camera Stick Dead Zone",
        hint: "How far the camera stick moves before the game reacts.",
        vals: PERCENT,
        names: DEAD_ZONE,
        fallback: 7,
    },
    Row {
        key: "PAD_DZ_LEFT",
        label: "Move Stick Dead Zone",
        hint: "How far the movement stick moves before the game reacts.",
        vals: PERCENT,
        names: DEAD_ZONE,
        fallback: 7,
    },
    Row {
        key: "PAD_CAM_ACCEL",
        label: "Camera Acceleration",
        hint: "How much the camera speeds up while you hold the stick.",
        vals: PERCENT,
        names: ACCEL,
        fallback: 0,
    },
    Row {
        key: "PAD_PORT_DZ",
        label: "Extra Dead Zone",
        hint: "The original port's own 24% dead zone on top of the game's.",
        vals: &["0", "1"],
        names: &["Off", "On (24%)"],
        fallback: 0,
    },
];

const PERCENT: &[&str] = &[
    "0", "5", "10", "15", "20", "25", "30", "35", "40", "45", "50", "55", "60", "65", "70", "75",
    "80", "85", "90", "95", "100",
];
const DEAD_ZONE: &[&str] = &[
    "0% (none)",
    "5%",
    "10%",
    "15%",
    "20%",
    "25%",
    "30%",
    "35% (original)",
    "40%",
    "45%",
    "50%",
    "55%",
    "60%",
    "65%",
    "70%",
    "75%",
    "80%",
    "85%",
    "90%",
    "95%",
    "100%",
];
const ACCEL: &[&str] = &[
    "Off",
    "5%",
    "10%",
    "15%",
    "20%",
    "25%",
    "30%",
    "35%",
    "40%",
    "45%",
    "50%",
    "55%",
    "60%",
    "65%",
    "70%",
    "75%",
    "80%",
    "85%",
    "90%",
    "95%",
    "100% (original)",
];

const GAME: &[Row] = &[
    Row {
        key: "PS3_LANG",
        label: "Language",
        hint: "Dialogue, subtitles and HUD. Korean and Chinese are text only.",
        vals: &[
            "english",
            "british",
            "french",
            "german",
            "italian",
            "spanish",
            "dutch",
            "polish",
            "portuguese",
            "russian",
            "korean",
            "chinese_t",
        ],
        names: &[
            "English (US)",
            "English (UK)",
            "French",
            "German",
            "Italian",
            "Spanish",
            "Dutch",
            "Polish",
            "Portuguese",
            "Russian",
            "Korean (text)",
            "Chinese (text)",
        ],
        fallback: 0,
    },
    Row {
        key: "TV_PIP",
        label: "TV Broadcasts",
        hint: "Story broadcasts (news and TV Jacker) play in the top right corner while they run on a TV nearby. Ads and cartoons stay on the TVs.",
        vals: &["1", "0"],
        names: &["Top Right Corner", "Only on TVs (original)"],
        fallback: 0,
    },
    Row {
        key: "JUMP_HZ",
        label: "Parkour Grab Search",
        hint: "How often the game looks for something to grab or land on while Cole is in the air. Fewer searches save CPU time in jumps. The PS3 did it about 30 times a second.",
        vals: &["0", "30", "45", "60", "90", "120"],
        names: &["Every Frame", "30 per Second", "45 per Second", "60 per Second", "90 per Second", "120 per Second"],
        fallback: 0,
    },
    Row {
        key: "SKIP_INTRO",
        label: "Skip Intro",
        hint: "Skips the logo movies and the autosave notice.",
        vals: &["0", "1"],
        names: &["Off", "On"],
        fallback: 0,
    },
];

/// Order the in-game menu writes the keys in.
const INI_ORDER: &[&str] = &[
    "FULLSCREEN",
    "RES_SCALE",
    "UPSCALER",
    "PRESENT_VSYNC",
    "BACK_BUFFERS",
    "UI_FPS_CAP",
    "LOW_LATENCY",
    "MEM_FULL",
    "KBM_GLYPHS",
    "PAD_ICONS",
    "PAD_CROSS",
    "PAD_MOUSE_SPEED",
    "PAD_PORT_DZ",
    "PAD_DZ_RIGHT",
    "PAD_DZ_LEFT",
    "PAD_CAM_ACCEL",
    "SHADOWS",
    "SHADOW_RES",
    "SHADOW_DIST",
    "DIST_BLUR",
    "TEX_ANISO",
    "TEX_MIPS",
    "LOD_CLASS_SCALE",
    "BLOCK_SLOTS",
    "MAP_ICONS",
    "TV_PIP",
    "HIDE_LAST",
    "LOD_SHADOW_ORIG",
    "CAR_PARK_SCALE",
    "ANIM_LOD",
    "ADAPT_LOD",
    "JUMP_HZ",
    "SKIP_INTRO",
    "PS3_LANG",
];

impl Row {
    fn find(&self, v: &str) -> Option<usize> {
        let v = v.trim();
        if v.is_empty() {
            return None;
        }
        self.vals.iter().position(|x| *x == v).or_else(|| {
            if self.key == "RES_SCALE" {
                let f: f64 = v.parse().ok()?;
                self.vals
                    .iter()
                    .position(|x| (x.parse::<f64>().unwrap_or(-9.0) - f).abs() < 0.01)
            } else {
                None
            }
        })
    }
}

// ---- which upscaler rows this build has --------------------------------------------------------

/// The DLSS / FSR rows only exist in a game built with those SDKs; their menu labels are then
/// compiled into the exe, so look for them. Cached per exe (size + modified time).
#[derive(Clone, Copy, Default)]
pub struct Features {
    pub dlss: bool,
    pub fsr: bool,
}

fn exe_stamp(exe: &Path) -> Option<String> {
    let m = std::fs::metadata(exe).ok()?;
    let t = m
        .modified()
        .ok()?
        .duration_since(std::time::UNIX_EPOCH)
        .ok()?
        .as_secs();
    Some(format!("{} {}", m.len(), t))
}

pub fn scan_features(exe: &Path, cache: &Path) -> Features {
    let stamp = exe_stamp(exe);
    if let (Some(stamp), Ok(txt)) = (&stamp, std::fs::read_to_string(cache)) {
        let mut it = txt.lines();
        if it.next() == Some(stamp.as_str()) {
            let mut f = Features::default();
            for l in it {
                match l.trim() {
                    "dlss" => f.dlss = true,
                    "fsr" => f.fsr = true,
                    _ => {}
                }
            }
            return f;
        }
    }
    let mut f = Features::default();
    let needles: [&[u8]; 2] = [b"DLSS Quality\0", b"FSR Quality\0"];
    if let Ok(mut file) = std::fs::File::open(exe) {
        use std::io::Read;
        let keep = 16usize;
        let mut buf = vec![0u8; 8 << 20];
        let mut have = 0usize;
        loop {
            let n = match file.read(&mut buf[have..]) {
                Ok(0) | Err(_) => break,
                Ok(n) => n,
            };
            let end = have + n;
            let hay = &buf[..end];
            for (i, nd) in needles.iter().enumerate() {
                let hit = if i == 0 { &mut f.dlss } else { &mut f.fsr };
                if !*hit {
                    *hit = hay.windows(nd.len()).any(|w| w == *nd);
                }
            }
            if f.dlss && f.fsr {
                break;
            }
            let tail = end.min(keep);
            buf.copy_within(end - tail..end, 0);
            have = tail;
        }
        if let Some(stamp) = stamp {
            let mut t = stamp;
            if f.dlss {
                t.push_str("\ndlss");
            }
            if f.fsr {
                t.push_str("\nfsr");
            }
            t.push('\n');
            let _ = std::fs::write(cache, t);
        }
    }
    f
}

// ---- settings model (shared by the window and the tests) ----------------------------------------

/// The cached exe scan, if it matches the exe (instant); `None` means a scan is needed.
fn cached_features(exe: &Path, cache: &Path) -> Option<Features> {
    let stamp = exe_stamp(exe)?;
    let txt = std::fs::read_to_string(cache).ok()?;
    let mut it = txt.lines();
    if it.next() != Some(stamp.as_str()) {
        return None;
    }
    let mut f = Features::default();
    for l in it {
        match l.trim() {
            "dlss" => f.dlss = true,
            "fsr" => f.fsr = true,
            _ => {}
        }
    }
    Some(f)
}

pub struct State {
    pub launch: Launch,
    /// Values on disk in settings.ini (all keys, incl. ones the window doesn't show).
    ini: BTreeMap<String, String>,
    /// What the game would use right now for each shown key (index into the row's values).
    effective: BTreeMap<&'static str, usize>,
    cur: BTreeMap<&'static str, usize>,
    pub features: Option<Features>,
    /// Also offer the options whose kit is not in this build yet (see `missing_kit`).
    kits: bool,
}

impl State {
    pub fn new(launch: Launch, kits: bool) -> Self {
        let ini = std::fs::read_to_string(launch.settings_path())
            .map(|t| {
                t.lines()
                    .filter(|l| !l.starts_with(';') && !l.starts_with('#'))
                    .filter_map(|l| l.split_once('='))
                    .map(|(k, v)| (k.trim().to_string(), v.trim().to_string()))
                    .collect()
            })
            .unwrap_or_default();
        let features = cached_features(&launch.exe, &launch.cache_path());
        let mut s = Self {
            launch,
            ini,
            effective: BTreeMap::new(),
            cur: BTreeMap::new(),
            features,
            kits,
        };
        s.sync_rows();
        s
    }

    pub fn set_features(&mut self, f: Features) {
        self.features = Some(f);
        self.sync_rows();
    }

    /// Groups of rows, in display order, with their headings.
    pub fn groups(&self) -> Vec<(&'static str, Vec<&'static Row>)> {
        // The tabs of the in-game menu: Video = display and picture size, Graphics = what is drawn and how.
        let (size, sync) = DISPLAY.split_at(2);
        let mut video: Vec<&'static Row> = size.iter().collect();
        if let Some(f) = self.features {
            match (f.dlss || self.kits, f.fsr || self.kits) {
                (true, true) => video.push(&UPSCALER_BOTH),
                (true, false) => video.push(&UPSCALER_DLSS),
                (false, true) => video.push(&UPSCALER_FSR),
                _ => video.push(&UPSCALER_FSR1),
            }
        }
        video.extend(sync.iter());
        vec![
            ("Video", video),
            ("Graphics", QUALITY.iter().collect()),
            ("Controls", CONTROLS.iter().collect()),
            ("Game", GAME.iter().collect()),
        ]
    }

    fn rows(&self) -> Vec<&'static Row> {
        self.groups().into_iter().flat_map(|(_, r)| r).collect()
    }

    /// The kit that has to be added before the game can use value `i` of a row.
    pub fn missing_kit(&self, r: &Row, i: usize) -> Option<&'static Kit> {
        let f = self.features?;
        let v = r.vals[i];
        match r.key {
            "UPSCALER" if !f.dlss && v.starts_with("dl") => Some(&sdk::DLSS),
            "UPSCALER" if !f.fsr && v.starts_with("fsr_") => Some(&sdk::FSR),
            _ => None,
        }
    }

    /// Write a value whose row may not be known yet (the new exe has not been looked through).
    pub fn set_value(&mut self, key: &str, v: &str) -> Result<(), String> {
        self.ini.insert(key.to_string(), v.to_string());
        self.cur.remove(key);
        self.effective.remove(key);
        self.sync_rows();
        self.save()
    }

    /// Choose value `i` of a row and write settings.ini.
    pub fn set(&mut self, r: &Row, i: usize) -> Result<(), String> {
        self.cur.insert(r.key, i);
        self.save()
    }

    /// A picture mod's switch (see mods.rs): on unless settings.ini or the launch file says 0, as in the game.
    pub fn mod_on(&self, key: &str) -> bool {
        let v = self
            .ini
            .get(key)
            .cloned()
            .or_else(|| self.launch.env_value(key));
        !v.is_some_and(|v| v.starts_with('0'))
    }

    pub fn set_mod(&mut self, key: &str, on: bool) -> Result<(), String> {
        let v = if on { "1" } else { "0" };
        let old = self.ini.insert(key.to_string(), v.to_string());
        self.save().inspect_err(|_| {
            match old {
                Some(o) => self.ini.insert(key.to_string(), o),
                None => self.ini.remove(key),
            };
        })
    }

    fn default_index(&self, r: &Row) -> usize {
        self.launch
            .env_value(r.key)
            .and_then(|v| r.find(&v))
            .unwrap_or(r.fallback)
    }

    fn sync_rows(&mut self) {
        for r in self.rows() {
            if self.effective.contains_key(r.key) {
                continue;
            }
            let k = self
                .ini
                .get(r.key)
                .and_then(|v| r.find(v))
                .filter(|&i| self.missing_kit(r, i).is_none())
                .unwrap_or_else(|| self.default_index(r));
            self.effective.insert(r.key, k);
            self.cur.insert(r.key, k);
        }
    }

    pub fn get(&self, r: &Row) -> usize {
        self.cur
            .get(r.key)
            .copied()
            .unwrap_or(r.fallback)
            .min(r.vals.len() - 1)
    }

    fn dirty(&self) -> bool {
        self.cur
            .iter()
            .any(|(k, v)| self.effective.get(k) != Some(v))
    }

    pub fn save(&mut self) -> Result<(), String> {
        let rows: Vec<&'static Row> = self.rows();
        let mut vals = self.ini.clone();
        for (k, &i) in &self.cur {
            if let Some(r) = rows.iter().find(|r| r.key == *k) {
                vals.insert(k.to_string(), r.vals[i.min(r.vals.len() - 1)].to_string());
            }
        }
        let mut t = String::from(
            "; inFamous recomp settings (written by the in-game Settings menu, F10). Loaded at startup; overrides the launcher.\n",
        );
        for k in INI_ORDER {
            if let Some(v) = vals.get(*k) {
                t.push_str(&format!("{k}={v}\n"));
            }
        }
        for (k, v) in &vals {
            if !INI_ORDER.contains(&k.as_str()) {
                t.push_str(&format!("{k}={v}\n"));
            }
        }
        std::fs::write(self.launch.settings_path(), t)
            .map_err(|e| format!("Could not save settings.ini: {e}"))?;
        self.ini = vals;
        self.effective = self.cur.clone();
        Ok(())
    }

    /// Back to the defaults, only for these rows (the page's, as in the game's menu).
    pub fn restore_defaults(&mut self, rows: &[&'static Row]) {
        for r in rows {
            let d = self.default_index(r);
            self.cur.insert(r.key, d);
        }
    }

    /// Play: save if needed, then start the game (or, `--settings-only`, just report success).
    pub fn play(&mut self) -> Result<(), String> {
        if self.dirty() {
            self.save()?;
        }
        if self.launch.settings_only {
            Ok(())
        } else {
            self.launch.start()
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// The launcher and the in-game menu write the same settings.ini: every row must exist on both sides.
    #[test]
    fn rows_match_the_in_game_menu() {
        let c =
            Path::new(env!("CARGO_MANIFEST_DIR")).join("../ps3recomp/libs/video/rsx_ui_overlay.c");
        let c = String::from_utf8_lossy(&std::fs::read(c).unwrap()).into_owned();
        let a = c.find("static MItem s_mi[] = {").unwrap();
        let menu = &c[a..a + c[a..].find("\n};").unwrap()];
        let macro_at = c.find("#define PCT21").unwrap();
        let known = format!("{}{menu}", &c[macro_at..a]);
        let upscalers = [
            &UPSCALER_BOTH,
            &UPSCALER_DLSS,
            &UPSCALER_FSR,
            &UPSCALER_FSR1,
        ];
        let mut rows: Vec<&Row> = DISPLAY
            .iter()
            .chain(QUALITY)
            .chain(CONTROLS)
            .chain(GAME)
            .collect();
        rows.extend(upscalers);
        for r in &rows {
            assert!(menu.contains(&format!("{{ \"{}\"", r.key)), "{}", r.key);
            assert_eq!(r.vals.len(), r.names.len(), "{}", r.key);
            assert!(r.fallback < r.vals.len(), "{}", r.key);
            assert!(INI_ORDER.contains(&r.key), "{}", r.key);
            for v in r.vals {
                assert!(known.contains(&format!("\"{v}\"")), "{} {v}", r.key);
            }
        }
        for line in menu.lines() {
            let Some(rest) = line.strip_prefix("    { \"") else {
                continue;
            };
            let key = rest.split('"').next().unwrap();
            // Only in test builds of the game, or left out of normal builds (PS3RECOMP_FSR_FG).
            if !["CUTSCENE_SKIP", "FSR_FG"].contains(&key) {
                assert!(rows.iter().any(|r| r.key == key), "{key}");
            }
        }
    }
}
