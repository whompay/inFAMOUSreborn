//! `inFamous.exe`: one program for everything. Without an installed game it installs it (Welcome, Requirements,
//! Your game, Install location, Installing); with one it is the launcher (Play, Settings, Mods, Saves, Updates).
//! The work itself is in `infamous_installer::setup` and `infamous_installer::launch`.
//!
//! `inFamous.exe --play` starts the game straight away, without a window.
//! Dev builds: `infamous-launch.exe --settings-only --cwd <dir> --exe <game exe>` shows the settings, saves
//! `<dir>/settings.ini` and exits 0 on Play (the script starts the game itself), or 1 when the window is closed.
#![cfg_attr(windows, windows_subsystem = "windows")]

use eframe::egui::{self, Color32, RichText, Stroke};
use infamous_installer::{
    icon as app_icon, launch, manifest::Manifest, mods, saves, sdk, setup, util,
};
use setup::{Check, GameInfo, GameProblem, GameSource, Installer, UpdateInfo};
use std::path::{Path, PathBuf};
use std::sync::{Arc, Mutex};

// ---- look ------------------------------------------------------------------------------------

const BG: Color32 = Color32::from_rgb(0x10, 0x13, 0x19);
const SIDE: Color32 = Color32::from_rgb(0x0A, 0x0C, 0x10);
const CARD: Color32 = Color32::from_rgb(0x18, 0x1D, 0x25);
const CARD_EDGE: Color32 = Color32::from_rgb(0x26, 0x2D, 0x38);
const TEXT: Color32 = Color32::from_rgb(0xE8, 0xEC, 0xF1);
const MUTED: Color32 = Color32::from_rgb(0x8B, 0x95, 0xA3);
const ACCENT: Color32 = Color32::from_rgb(0x3D, 0xA9, 0xFC);
const ACCENT_HI: Color32 = Color32::from_rgb(0x6C, 0xC0, 0xFF);
const OK: Color32 = Color32::from_rgb(0x3F, 0xB9, 0x50);
const WARN: Color32 = Color32::from_rgb(0xE3, 0xA0, 0x08);
const BAD: Color32 = Color32::from_rgb(0xF8, 0x51, 0x49);

fn style(ctx: &egui::Context) {
    let mut s = (*ctx.style()).clone();
    use egui::{FontFamily::Proportional, FontId, TextStyle};
    s.text_styles = [
        (TextStyle::Heading, FontId::new(26.0, Proportional)),
        (TextStyle::Body, FontId::new(15.0, Proportional)),
        (TextStyle::Button, FontId::new(15.0, Proportional)),
        (TextStyle::Small, FontId::new(12.5, Proportional)),
        (
            TextStyle::Monospace,
            FontId::new(12.5, egui::FontFamily::Monospace),
        ),
    ]
    .into();
    s.spacing.item_spacing = egui::vec2(10.0, 10.0);
    s.spacing.button_padding = egui::vec2(16.0, 8.0);
    s.spacing.interact_size.y = 32.0;
    let mut v = egui::Visuals::dark();
    v.override_text_color = Some(TEXT);
    v.panel_fill = BG;
    v.window_fill = BG;
    v.extreme_bg_color = Color32::from_rgb(0x0C, 0x0F, 0x14);
    v.faint_bg_color = CARD;
    v.hyperlink_color = ACCENT_HI;
    v.selection.bg_fill = ACCENT.linear_multiply(0.6);
    v.selection.stroke = Stroke::new(1.0_f32, ACCENT_HI);
    let r = egui::Rounding::same(7.0);
    for w in [
        &mut v.widgets.noninteractive,
        &mut v.widgets.inactive,
        &mut v.widgets.hovered,
        &mut v.widgets.active,
        &mut v.widgets.open,
    ] {
        w.rounding = r;
    }
    v.widgets.inactive.weak_bg_fill = Color32::from_rgb(0x22, 0x28, 0x32);
    v.widgets.inactive.bg_fill = Color32::from_rgb(0x22, 0x28, 0x32);
    v.widgets.inactive.bg_stroke = Stroke::new(1.0_f32, CARD_EDGE);
    v.widgets.hovered.weak_bg_fill = Color32::from_rgb(0x2B, 0x33, 0x40);
    v.widgets.hovered.bg_fill = Color32::from_rgb(0x2B, 0x33, 0x40);
    v.widgets.hovered.bg_stroke = Stroke::new(1.0_f32, ACCENT.linear_multiply(0.7));
    v.widgets.active.weak_bg_fill = Color32::from_rgb(0x33, 0x3C, 0x4A);
    v.widgets.noninteractive.bg_stroke = Stroke::new(1.0_f32, CARD_EDGE);
    v.widgets.active.fg_stroke = Stroke::new(2.0_f32, Color32::WHITE);
    v.widgets.noninteractive.fg_stroke = Stroke::new(1.0_f32, TEXT);
    s.visuals = v;
    // Windows in light mode would otherwise swap in egui's light theme.
    ctx.set_theme(egui::ThemePreference::Dark);
    ctx.set_style_of(egui::Theme::Dark, s.clone());
    ctx.set_style_of(egui::Theme::Light, s);
}

fn primary(text: &str) -> egui::Button<'static> {
    egui::Button::new(
        RichText::new(text)
            .color(Color32::from_rgb(0x05, 0x10, 0x1C))
            .strong()
            .size(15.5),
    )
    .fill(ACCENT)
    .min_size(egui::vec2(120.0, 38.0))
    .rounding(8.0_f32)
}

fn secondary(text: &str) -> egui::Button<'static> {
    egui::Button::new(RichText::new(text).size(15.0))
        .min_size(egui::vec2(100.0, 38.0))
        .rounding(8.0_f32)
}

fn card<R>(ui: &mut egui::Ui, add: impl FnOnce(&mut egui::Ui) -> R) -> R {
    egui::Frame::none()
        .fill(CARD)
        .stroke(Stroke::new(1.0_f32, CARD_EDGE))
        .rounding(10.0_f32)
        .inner_margin(egui::Margin::symmetric(18.0, 14.0))
        .show(ui, |ui| {
            ui.set_width(ui.available_width());
            add(ui)
        })
        .inner
}

#[derive(Clone, Copy, PartialEq)]
enum Icon {
    Ok,
    Bad,
    Warn,
    Busy,
    Dot,
}

fn icon(ui: &mut egui::Ui, kind: Icon) {
    let (rect, _) = ui.allocate_exact_size(egui::vec2(22.0, 22.0), egui::Sense::hover());
    let c = rect.center();
    let p = ui.painter();
    match kind {
        Icon::Busy => {
            egui::Spinner::new()
                .size(18.0)
                .color(ACCENT)
                .paint_at(ui, rect.shrink(2.0));
        }
        Icon::Ok => {
            p.circle_filled(c, 10.0, OK);
            let s = Stroke::new(2.4_f32, Color32::WHITE);
            p.line_segment([c + egui::vec2(-4.5, 0.5), c + egui::vec2(-1.2, 3.8)], s);
            p.line_segment([c + egui::vec2(-1.2, 3.8), c + egui::vec2(5.0, -3.5)], s);
        }
        Icon::Bad => {
            p.circle_filled(c, 10.0, BAD);
            let s = Stroke::new(2.4_f32, Color32::WHITE);
            p.line_segment([c + egui::vec2(-4.0, -4.0), c + egui::vec2(4.0, 4.0)], s);
            p.line_segment([c + egui::vec2(4.0, -4.0), c + egui::vec2(-4.0, 4.0)], s);
        }
        Icon::Warn => {
            p.circle_filled(c, 10.0, WARN);
            let s = Stroke::new(2.6_f32, Color32::from_rgb(0x20, 0x16, 0x00));
            p.line_segment([c + egui::vec2(0.0, -5.0), c + egui::vec2(0.0, 1.5)], s);
            p.circle_filled(
                c + egui::vec2(0.0, 5.0),
                1.5,
                Color32::from_rgb(0x20, 0x16, 0x00),
            );
        }
        Icon::Dot => {
            p.circle_stroke(c, 9.0, Stroke::new(1.5_f32, MUTED));
        }
    }
}

/// An on/off switch; true when it was clicked.
fn switch(ui: &mut egui::Ui, on: bool, label: &str) -> bool {
    let (rect, r) = ui.allocate_exact_size(egui::vec2(46.0, 24.0), egui::Sense::click());
    r.widget_info(|| egui::WidgetInfo::selected(egui::WidgetType::Checkbox, true, on, label));
    let t = ui.ctx().animate_bool_responsive(r.id, on);
    let p = ui.painter();
    let off = Color32::from_rgb(0x33, 0x3C, 0x4A);
    p.rect_filled(rect, 12.0_f32, if on { ACCENT } else { off });
    if r.hovered() || r.has_focus() {
        p.rect_stroke(rect, 12.0_f32, Stroke::new(1.0_f32, ACCENT_HI));
    }
    let x = egui::lerp(rect.left() + 12.0..=rect.right() - 12.0, t);
    p.circle_filled(egui::pos2(x, rect.center().y), 8.5, Color32::WHITE);
    r.clicked()
}

/// The zig-zag bolt, in a `size` box at `origin`.
fn bolt_points(origin: egui::Pos2, size: f32) -> Vec<egui::Pos2> {
    [(0.64, 0.04), (0.28, 0.52), (0.62, 0.47), (0.34, 0.96)]
        .iter()
        .map(|&(x, y)| origin + egui::vec2(x * size, y * size))
        .collect()
}

fn window_icon() -> egui::IconData {
    egui::IconData {
        rgba: app_icon::bolt_rgba(64),
        width: 64,
        height: 64,
    }
}

// ---- state -----------------------------------------------------------------------------------

#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord)]
enum Page {
    // the launcher
    Home,
    Settings,
    Mods,
    Saves,
    Manage,
    // installing
    Welcome,
    Requirements,
    Game,
    Location,
    Installing,
}

const MENU: [(Page, &str); 5] = [
    (Page::Home, "Play"),
    (Page::Settings, "Settings"),
    (Page::Mods, "Mods"),
    (Page::Saves, "Saves"),
    (Page::Manage, "Updates"),
];

const PAGES: [(Page, &str); 5] = [
    (Page::Welcome, "Welcome"),
    (Page::Requirements, "Requirements"),
    (Page::Game, "Your game"),
    (Page::Location, "Install location"),
    (Page::Installing, "Installing"),
];

#[derive(Clone)]
enum GameState {
    None,
    Checking,
    Ok(GameInfo),
    Problem(GameProblem),
}

#[derive(Clone)]
enum UpdState {
    Checking,
    Done(Result<UpdateInfo, String>),
}

/// Mods being unpacked in the background.
enum ModsJob {
    Idle,
    Busy,
    Done(Result<String, String>),
}

struct Reqs {
    python: Check,
    tools: Check,
    log: Vec<String>,
}

/// What the Saves page shows; looked up when it opens and after every change.
struct SavesPage {
    saves: Vec<saves::Save>,
    backups: Vec<saves::Backup>,
    /// Asked once more before saves are replaced: from where, and what this is.
    confirm: Option<(PathBuf, String)>,
}

/// A DLSS / FSR option was chosen that is not in this build: may its files be downloaded?
struct AskKit {
    kit: &'static sdk::Kit,
    /// The option, set when the kit is in.
    key: &'static str,
    value: &'static str,
    license: Arc<Mutex<Option<Result<String, String>>>>,
    cards: Arc<Mutex<Option<Vec<String>>>>,
}

/// A kit being added, and the option to set afterwards.
#[derive(Clone, Copy)]
struct AddKit {
    kit: &'static sdk::Kit,
    key: &'static str,
    value: &'static str,
}

struct App {
    page: Page,
    /// The open sub-tab of Settings.
    tab: usize,
    source: Option<setup::Source>,
    payload_bytes: u64,
    load_error: Option<String>,
    title: String,
    /// None when `load_error` is set.
    manifest: Option<Manifest>,
    update_repo: Option<String>,
    update_branch: String,
    repaint: Arc<dyn Fn() + Send + Sync>,

    reqs: Arc<Mutex<Reqs>>,
    show_req_log: bool,

    game: Option<GameSource>,
    game_state: Arc<Mutex<(u64, GameState)>>,
    game_gen: u64,
    rpcs3: Option<PathBuf>,
    rpcs3_searched: bool,

    location: String,
    desktop: bool,
    start_menu: bool,

    installer: Option<Installer>,
    show_log: bool,
    confirm_cancel: bool,

    /// An existing installation found at the default location (or picked), offered for updating.
    existing: Option<PathBuf>,
    upd: Arc<Mutex<(u64, UpdState)>>,
    upd_gen: u64,
    updating: bool,
    repairing: bool,

    /// The installed game this window starts, and its settings.
    home: Option<PathBuf>,
    game_settings: Option<launch::State>,
    features: Arc<Mutex<Option<launch::Features>>>,
    home_error: Option<String>,
    /// What is in the mods folder; looked up when the Mods page opens and by Refresh.
    mods: Option<mods::Found>,
    mods_note: Option<Result<String, String>>,
    mods_job: Arc<Mutex<ModsJob>>,
    saves: Option<SavesPage>,
    saves_note: Option<Result<String, String>>,
    /// The question or the answer is at the top of the page.
    saves_top: bool,
    /// Shown under the title once after an install, update or repair.
    notice: Option<String>,
    settings_only: bool,
    ask_kit: Option<AskKit>,
    adding: Option<AddKit>,
}

/// What the program was started for.
enum Start {
    /// The launcher if a game is installed, else the installer.
    Normal,
    /// `--settings-only`
    Settings(launch::Launch),
}

impl App {
    fn new(cc: &eframe::CreationContext<'_>, start: Start) -> Self {
        style(&cc.egui_ctx);
        let ctx = cc.egui_ctx.clone();
        let repaint: Arc<dyn Fn() + Send + Sync> = Arc::new(move || ctx.request_repaint());
        let setup_exe = std::env::current_exe().unwrap_or_default();
        let mut app = App {
            page: Page::Welcome,
            tab: 0,
            source: None,
            payload_bytes: 0,
            load_error: None,
            title: "inFamous".into(),
            manifest: None,
            update_repo: None,
            update_branch: "main".into(),
            repaint,
            reqs: Arc::new(Mutex::new(Reqs {
                python: Check::Unknown,
                tools: Check::Unknown,
                log: Vec::new(),
            })),
            show_req_log: false,
            game: None,
            game_state: Arc::new(Mutex::new((0, GameState::None))),
            game_gen: 0,
            rpcs3: None,
            rpcs3_searched: false,
            location: String::new(),
            desktop: true,
            start_menu: true,
            installer: None,
            show_log: false,
            confirm_cancel: false,
            existing: None,
            upd: Arc::new(Mutex::new((0, UpdState::Checking))),
            upd_gen: 0,
            updating: false,
            repairing: false,
            home: None,
            game_settings: None,
            features: Arc::new(Mutex::new(None)),
            home_error: None,
            mods: None,
            mods_note: None,
            mods_job: Arc::new(Mutex::new(ModsJob::Idle)),
            saves: None,
            saves_note: None,
            saves_top: false,
            notice: None,
            settings_only: false,
            ask_kit: None,
            adding: None,
        };
        if let Start::Settings(l) = start {
            app.settings_only = true;
            app.set_launch(l);
            app.page = Page::Settings;
            return app;
        }
        match setup::find_source(&setup_exe) {
            Ok(info) => {
                app.payload_bytes = info.bytes;
                app.title = info.manifest.game_title.clone();
                app.update_repo = info.manifest.update_repo.clone();
                app.update_branch = info.manifest.update_branch.clone();
                app.manifest = Some(info.manifest);
                app.source = Some(info.source);
            }
            Err(e) => app.load_error = Some(e),
        }
        app.location = util::path_str(&setup::default_location(
            &app.title,
            app.update_repo.as_deref(),
        ));
        app.check_reqs();
        if let Some(dir) = setup::installed_location(&app.title, app.update_repo.as_deref()) {
            app.open_home(dir);
        }
        // For screenshots / testing: open on a given page.
        if let Ok(pg) = std::env::var("INFAMOUS_SETUP_PAGE") {
            app.page = match pg.as_str() {
                "home" => Page::Home,
                "settings" => Page::Settings,
                "mods" => Page::Mods,
                "saves" => Page::Saves,
                "manage" => Page::Manage,
                "requirements" => Page::Requirements,
                "game" => Page::Game,
                "location" => Page::Location,
                _ => Page::Welcome,
            };
            if let Ok(g) = std::env::var("INFAMOUS_SETUP_GAME") {
                let p = PathBuf::from(g);
                app.set_game(if p.is_dir() {
                    GameSource::Folder(p)
                } else {
                    GameSource::Iso { path: p, key: None }
                });
            }
        }
        app
    }

    /// Show the launcher for the game installed in `dir`.
    fn open_home(&mut self, dir: PathBuf) {
        self.location = util::path_str(&dir);
        self.home_error = None;
        self.game_settings = None;
        self.mods = None;
        self.mods_note = None;
        self.saves = None;
        self.saves_note = None;
        match launch::Launch::load(&dir) {
            Ok(l) if l.exe.is_file() => self.set_launch(l),
            Ok(l) => self.home_error = Some(format!("{} is missing.", l.exe.display())),
            Err(e) => self.home_error = Some(e),
        }
        self.find_existing(dir.clone());
        self.home = Some(dir);
        self.updating = false;
        self.adding = None;
        self.page = Page::Home;
    }

    fn set_launch(&mut self, l: launch::Launch) {
        let (exe, cache) = (l.exe.clone(), l.cache_path());
        // Adding a kit rebuilds the game, which needs an installation and the port's files.
        let kits = !self.settings_only && self.source.is_some() && self.manifest.is_some();
        let st = launch::State::new(l, kits);
        *self.features.lock().unwrap() = None;
        if st.features.is_none() {
            // Which upscalers this build has is only known after a look through the game's exe.
            let (out, rp) = (self.features.clone(), self.repaint.clone());
            std::thread::spawn(move || {
                let f = launch::scan_features(&exe, &cache);
                *out.lock().unwrap() = Some(f);
                rp();
            });
        }
        self.game_settings = Some(st);
    }

    fn play(&mut self, ctx: &egui::Context) {
        let Some(s) = &mut self.game_settings else {
            return;
        };
        match s.play() {
            Ok(()) if self.settings_only => std::process::exit(0),
            Ok(()) => ctx.send_viewport_cmd(egui::ViewportCommand::Close),
            Err(e) => self.home_error = Some(e),
        }
    }

    /// Run the installer over the existing install again: it checks every file and redoes what is missing.
    fn repair(&mut self) {
        let (Some(dir), Some(source), Some(m)) =
            (self.home.clone(), self.source.clone(), &self.manifest)
        else {
            return;
        };
        let default = || dir.join(m.editions[0].link_name.as_deref().unwrap_or_default());
        let opts = setup::InstallOpts {
            source,
            game: GameSource::Folder(m.installed_game(&dir).unwrap_or_else(default)),
            location: dir,
            rpcs3: setup::find_rpcs3(),
            desktop_shortcut: false,
            start_menu: false,
            game_title: self.title.clone(),
            link_name: String::new(), // the game is a folder: nothing is copied
            keep: true,
            kit: self.adding.map(|a| a.kit),
        };
        self.installer = Some(Installer::start(opts, self.repaint.clone()));
        self.repairing = true;
        self.updating = false;
        self.confirm_cancel = false;
        self.show_log = false;
        self.page = Page::Installing;
    }

    /// Ask before a kit is downloaded, with its real license text.
    fn ask_for_kit(&mut self, kit: &'static sdk::Kit, key: &'static str, value: &'static str) {
        let (license, cards) = (Arc::new(Mutex::new(None)), Arc::new(Mutex::new(None)));
        let (l, c, rp) = (license.clone(), cards.clone(), self.repaint.clone());
        std::thread::spawn(move || {
            let t = kit.license();
            *l.lock().unwrap() = Some(t);
            rp();
        });
        let rp = self.repaint.clone();
        std::thread::spawn(move || {
            let n = sdk::graphics_cards();
            *c.lock().unwrap() = Some(n);
            rp();
        });
        self.ask_kit = Some(AskKit {
            kit,
            key,
            value,
            license,
            cards,
        });
    }

    /// The question itself, over the page.
    fn kit_question(&mut self, ctx: &egui::Context) {
        let Some(a) = &self.ask_kit else { return };
        let (k, key, value) = (a.kit, a.key, a.value);
        let license = a.license.lock().unwrap().clone();
        let cards = a.cards.lock().unwrap().clone();
        let running = self
            .game_settings
            .as_ref()
            .is_some_and(|s| saves::running(&s.launch.exe));
        let screen = ctx.screen_rect();
        // Darkens the page and keeps clicks away from it.
        egui::Area::new("kit-shade".into())
            .order(egui::Order::Middle)
            .fixed_pos(screen.min)
            .show(ctx, |ui| {
                ui.allocate_response(screen.size(), egui::Sense::click_and_drag());
                ui.painter()
                    .rect_filled(screen, 0.0, Color32::from_black_alpha(170));
            });
        let (mut yes, mut no, mut retry) = (false, false, false);
        egui::Area::new("kit".into())
            .order(egui::Order::Foreground)
            .anchor(egui::Align2::CENTER_CENTER, egui::Vec2::ZERO)
            .show(ctx, |ui| {
                egui::Frame::none()
                    .fill(BG)
                    .stroke(Stroke::new(1.0_f32, CARD_EDGE))
                    .rounding(12.0_f32)
                    .inner_margin(22.0_f32)
                    .show(ui, |ui| {
                        ui.set_width(600.0);
                        ui.spacing_mut().item_spacing.y = 7.0;
                        ui.label(RichText::new(format!("Add {}?", k.name)).size(24.0));
                        ui.label(format!("This adds {}.", k.gives));
                        ui.label(
                            RichText::new(format!(
                                "The files belong to {} and are not part of this port. If you agree to {}'s license, the \
                                 launcher downloads them from {}'s own page (version {}, {}) and builds the game again, \
                                 which takes some minutes.",
                                k.owner,
                                k.owner,
                                k.owner,
                                k.version,
                                util::human_bytes(k.bytes())
                            ))
                            .color(MUTED),
                        );
                        let fits = match (&cards, k.card) {
                            (Some(c), Some(want)) if !c.is_empty() => {
                                c.iter().any(|n| n.contains(want))
                            }
                            _ => true,
                        };
                        let mut card_text = k.needs.to_string();
                        if let Some(c) = cards.as_ref().filter(|c| !c.is_empty()) {
                            card_text += &format!(" Yours: {}.", c.join(", "));
                        }
                        if !fits {
                            card_text += " It will probably not work on this PC.";
                        }
                        ui.label(RichText::new(card_text).color(if fits { MUTED } else { WARN }));
                        ui.label(RichText::new(k.terms).color(MUTED));
                        ui.horizontal(|ui| {
                            ui.label(RichText::new(format!("{}'s license", k.owner)).strong());
                            if ui.link(RichText::new("Open in browser").color(ACCENT_HI)).clicked() {
                                setup::open_url(&k.license_page());
                            }
                            if ui.link(RichText::new("Where the files come from").color(ACCENT_HI)).clicked() {
                                setup::open_url(&k.page());
                            }
                        });
                        let text = match &license {
                            None => "Loading the license...",
                            Some(Ok(t)) => t,
                            Some(Err(e)) => e,
                        };
                        egui::Frame::none()
                            .fill(Color32::from_rgb(0x0B, 0x0D, 0x12))
                            .stroke(Stroke::new(1.0_f32, CARD_EDGE))
                            .rounding(8.0_f32)
                            .inner_margin(10.0_f32)
                            .show(ui, |ui| {
                                egui::ScrollArea::vertical()
                                    .max_height(150.0)
                                    .auto_shrink([false, false])
                                    .show(ui, |ui| {
                                        ui.label(RichText::new(text).size(12.5).color(
                                            if matches!(license, Some(Err(_))) {
                                                BAD
                                            } else {
                                                Color32::from_rgb(0xB8, 0xC2, 0xCF)
                                            },
                                        ));
                                    });
                            });
                        if running {
                            ui.label(RichText::new("Close the game first.").color(WARN));
                        }
                        ui.add_space(4.0);
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Min), |ui| {
                            ui.set_height(38.0);
                            if matches!(license, Some(Err(_))) {
                                retry = ui.add(primary("Try again")).clicked();
                            } else {
                                let can = matches!(license, Some(Ok(_))) && !running;
                                yes = ui
                                    .add_enabled(can, primary("I agree, download"))
                                    .clicked();
                            }
                            no = ui.add(secondary("No")).clicked();
                        });
                    });
            });
        no |= ctx.input(|i| i.key_pressed(egui::Key::Escape));
        if yes {
            self.ask_kit = None;
            self.adding = Some(AddKit { kit: k, key, value });
            self.repair();
        } else if no {
            self.ask_kit = None;
        } else if retry {
            self.ask_for_kit(k, key, value);
        }
    }

    /// Remember `dir` if it holds an installation and ask its installer whether GitHub has an update.
    fn find_existing(&mut self, dir: PathBuf) -> bool {
        if !setup::is_installed(&dir) {
            return false;
        }
        self.existing = Some(dir.clone());
        self.upd_gen += 1;
        let gen = self.upd_gen;
        *self.upd.lock().unwrap() = (gen, UpdState::Checking);
        let (st, repaint) = (self.upd.clone(), self.repaint.clone());
        let update_repo = self.update_repo.clone();
        let update_branch = self.update_branch.clone();
        std::thread::spawn(move || {
            let r = setup::check_update(&dir, update_repo.as_deref(), &update_branch);
            let mut g = st.lock().unwrap();
            if g.0 == gen {
                g.1 = UpdState::Done(r);
            }
            drop(g);
            repaint();
        });
        true
    }

    fn start_update(&mut self) {
        let Some(dir) = self.existing.clone() else {
            return;
        };
        let Some(source) = self.source.clone() else {
            return;
        };
        self.location = util::path_str(&dir);
        self.installer = Some(Installer::start_update(
            dir,
            self.title.clone(),
            source,
            self.update_repo.clone(),
            self.update_branch.clone(),
            self.repaint.clone(),
        ));
        self.updating = true;
        self.adding = None;
        self.repairing = false;
        self.confirm_cancel = false;
        self.show_log = false;
        self.page = Page::Installing;
    }

    fn update_card(&mut self, ui: &mut egui::Ui) {
        let Some(dir) = self.existing.clone() else {
            return;
        };
        let st = self.upd.lock().unwrap().1.clone();
        let mut do_update = false;
        let mut recheck = false;
        card(ui, |ui| {
            ui.horizontal(|ui| {
                icon(
                    ui,
                    match &st {
                        UpdState::Checking => Icon::Busy,
                        UpdState::Done(Ok(i)) if i.available => Icon::Warn,
                        UpdState::Done(Ok(_)) => Icon::Ok,
                        UpdState::Done(Err(_)) => Icon::Bad,
                    },
                );
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 3.0;
                    ui.label(
                        RichText::new(format!(
                            "{} is installed in {}",
                            self.title,
                            util::path_str(&dir)
                        ))
                        .strong(),
                    );
                    let (text, color) = match &st {
                        UpdState::Checking => {
                            ("Checking GitHub for a newer version...".to_string(), MUTED)
                        }
                        UpdState::Done(Ok(i)) if i.available && i.files > 0 => (
                            format!(
                                "An update is available (version {}): {} changed file(s), {}.",
                                i.version,
                                i.files,
                                util::human_bytes(i.bytes)
                            ),
                            ACCENT_HI,
                        ),
                        UpdState::Done(Ok(i)) if i.available => (
                            "The last update did not finish; Update finishes it.".to_string(),
                            ACCENT_HI,
                        ),
                        UpdState::Done(Ok(i)) => {
                            (format!("Up to date (version {}).", i.version), OK)
                        }
                        UpdState::Done(Err(e)) => (e.clone(), BAD),
                    };
                    ui.label(RichText::new(text).small().color(color));
                });
            });
            ui.add_space(6.0);
            ui.horizontal(|ui| {
                let can = !matches!(st, UpdState::Checking);
                if ui.add_enabled(can, primary("Update now")).on_hover_text("Download only the files that changed on GitHub, then rebuild what they affect.").clicked() {
                    do_update = true;
                }
                if ui.add_enabled(can, secondary("Check again")).clicked() {
                    recheck = true;
                }
            });
        });
        if do_update {
            self.start_update();
        } else if recheck {
            self.find_existing(dir);
        }
    }

    fn check_reqs(&self) {
        {
            let mut r = self.reqs.lock().unwrap();
            r.python = Check::Checking;
            r.tools = Check::Checking;
        }
        let (reqs, rp) = (self.reqs.clone(), self.repaint.clone());
        std::thread::spawn(move || {
            setup::refresh_path();
            let py = setup::check_python();
            reqs.lock().unwrap().python = py;
            rp();
            let t = setup::check_build_tools();
            reqs.lock().unwrap().tools = t;
            rp();
        });
    }

    fn install_req(&self, python: bool) {
        {
            let mut r = self.reqs.lock().unwrap();
            let msg = if python {
                "Installing Python..."
            } else {
                "Installing the C++ build tools (a few GB; this can take a while)..."
            };
            if python {
                r.python = Check::Installing(msg.into());
            } else {
                r.tools = Check::Installing(msg.into());
            }
        }
        let (reqs, rp) = (self.reqs.clone(), self.repaint.clone());
        std::thread::spawn(move || {
            let log = {
                let reqs = reqs.clone();
                let rp = rp.clone();
                move |l: String| {
                    reqs.lock().unwrap().log.push(l);
                    rp();
                }
            };
            let r = if python {
                setup::install_python(&log)
            } else {
                setup::install_build_tools(&log)
            };
            let state = match r {
                Ok(()) => {
                    if python {
                        setup::check_python()
                    } else {
                        setup::check_build_tools()
                    }
                }
                Err(e) => Check::Missing(e),
            };
            let mut g = reqs.lock().unwrap();
            if python {
                g.python = state;
            } else {
                g.tools = state;
            }
            drop(g);
            rp();
        });
    }

    fn set_game(&mut self, src: GameSource) {
        self.game = Some(src.clone());
        self.game_gen += 1;
        let gen = self.game_gen;
        *self.game_state.lock().unwrap() = (gen, GameState::Checking);
        let (st, rp, ids) = (
            self.game_state.clone(),
            self.repaint.clone(),
            self.manifest
                .as_ref()
                .map(|m| m.title_ids())
                .unwrap_or_default(),
        );
        std::thread::spawn(move || {
            let r = match setup::check_game(&src, &ids) {
                Ok(i) => GameState::Ok(i),
                Err(p) => GameState::Problem(p),
            };
            let mut g = st.lock().unwrap();
            if g.0 == gen {
                g.1 = r;
            }
            drop(g);
            rp();
        });
    }

    fn game_info(&self) -> Option<GameInfo> {
        match &self.game_state.lock().unwrap().1 {
            GameState::Ok(i) => Some(i.clone()),
            _ => None,
        }
    }

    fn location_problem(&self) -> Option<String> {
        let dir = Path::new(self.location.trim());
        setup::location_problem(dir, self.update_repo.as_deref())
    }

    fn can_continue(&self) -> bool {
        match self.page {
            Page::Welcome => self.load_error.is_none(),
            Page::Requirements => {
                let r = self.reqs.lock().unwrap();
                matches!(r.python, Check::Ok(_)) && matches!(r.tools, Check::Ok(_))
            }
            Page::Game => match self.game_info() {
                Some(i) => {
                    !i.needs_rpcs3 || self.rpcs3.as_ref().map(|p| p.is_file()).unwrap_or(false)
                }
                None => false,
            },
            Page::Location => !self.location.trim().is_empty() && self.location_problem().is_none(),
            _ => false,
        }
    }

    fn start_install(&mut self) {
        let (Some(game), Some(source)) = (self.game.clone(), self.source.clone()) else {
            return;
        };
        let info = self.game_info();
        let needs = info.as_ref().map(|i| i.needs_rpcs3).unwrap_or(true);
        let opts = setup::InstallOpts {
            source,
            location: PathBuf::from(self.location.trim()),
            game,
            rpcs3: if needs { self.rpcs3.clone() } else { None },
            desktop_shortcut: self.desktop,
            start_menu: self.start_menu,
            game_title: self.title.clone(),
            link_name: self
                .manifest
                .as_ref()
                .zip(info)
                .and_then(|(m, i)| m.edition(&i.title_id).link_name.clone())
                .unwrap_or_default(),
            keep: false,
            kit: None,
        };
        self.adding = None;
        self.installer = Some(Installer::start(opts, self.repaint.clone()));
        self.repairing = false;
        self.updating = false;
        self.confirm_cancel = false;
        self.page = Page::Installing;
    }

    // ---- pages ---------------------------------------------------------------------------

    fn heading(ui: &mut egui::Ui, title: &str, sub: &str) {
        ui.scope(|ui| {
            ui.spacing_mut().item_spacing.y = 4.0;
            ui.label(RichText::new(title).heading().strong());
            if !sub.is_empty() {
                ui.label(RichText::new(sub).color(MUTED));
            }
        });
        ui.add_space(12.0);
    }

    fn page_welcome(&mut self, ui: &mut egui::Ui) {
        Self::heading(
            ui,
            &format!("Welcome to {} for PC", self.title),
            "The game is not installed yet. This program builds the PC version from your own copy of it, and starts it from then on.",
        );
        if let Some(e) = &self.load_error {
            card(ui, |ui| {
                ui.horizontal(|ui| {
                    icon(ui, Icon::Bad);
                    ui.vertical(|ui| ui.label(RichText::new(e).color(BAD)));
                });
            });
            return;
        }
        card(ui, |ui| {
            ui.label(RichText::new("You will need").strong());
            for (t, d) in [
                ("Your game", format!("A disc image (.iso) or game folder of {}: {}.", self.title, self.manifest.as_ref().map(|m| m.releases()).unwrap_or_default())),
                ("Disk space", format!("About {} free.", util::human_bytes(setup::space_needed(self.payload_bytes, 12 << 30)))),
                ("Time", "The first build takes roughly 10 to 30 minutes, depending on your PC. It runs on its own.".into()),
            ] {
                ui.horizontal(|ui| {
                    icon(ui, Icon::Dot);
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 2.0;
                        ui.label(RichText::new(t).strong());
                        ui.label(RichText::new(d).color(MUTED));
                    });
                });
            }
        });
        ui.add_space(6.0);
        ui.label(RichText::new("No game files are included in this program. Everything is made from your disc on your PC.").small().color(MUTED));
    }

    fn page_requirements(&mut self, ui: &mut egui::Ui) {
        Self::heading(
            ui,
            "Requirements",
            "The game is compiled on your PC, so it needs these free tools.",
        );
        let (python, tools, nlog) = {
            let r = self.reqs.lock().unwrap();
            (r.python.clone(), r.tools.clone(), r.log.len())
        };
        let busy = matches!(python, Check::Installing(_)) || matches!(tools, Check::Installing(_));
        let mut install = None;
        for (i, (name, what, c)) in [
            (
                "Python 3",
                "Runs the tools that rebuild the game code.",
                &python,
            ),
            (
                "Visual Studio Build Tools + Clang",
                "The C++ compiler. A free download from Microsoft (several GB).",
                &tools,
            ),
        ]
        .into_iter()
        .enumerate()
        {
            card(ui, |ui| {
                ui.horizontal(|ui| {
                    icon(
                        ui,
                        match c {
                            Check::Ok(_) => Icon::Ok,
                            Check::Missing(_) => Icon::Bad,
                            _ => Icon::Busy,
                        },
                    );
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 3.0;
                        ui.horizontal(|ui| {
                            ui.label(RichText::new(name).strong());
                            if let Check::Missing(_) = c {
                                ui.with_layout(
                                    egui::Layout::right_to_left(egui::Align::Center),
                                    |ui| {
                                        if ui.add_enabled(!busy, primary("Install")).clicked() {
                                            install = Some(i == 0);
                                        }
                                    },
                                );
                            }
                        });
                        let (txt, col) = match c {
                            Check::Ok(s) => (s.clone(), MUTED),
                            Check::Missing(s) => (format!("Not found. {}\n{s}", what), WARN),
                            Check::Installing(s) => (s.clone(), ACCENT_HI),
                            Check::Checking | Check::Unknown => ("Checking...".into(), MUTED),
                        };
                        ui.label(RichText::new(txt).small().color(col));
                    });
                });
            });
        }
        if let Some(py) = install {
            self.install_req(py);
        }
        ui.horizontal(|ui| {
            if ui.add_enabled(!busy, secondary("Check again")).clicked() {
                self.check_reqs();
            }
            if nlog > 0
                && ui
                    .add(secondary(if self.show_req_log {
                        "Hide details"
                    } else {
                        "Show details"
                    }))
                    .clicked()
            {
                self.show_req_log = !self.show_req_log;
            }
        });
        if self.show_req_log {
            let log = self.reqs.lock().unwrap().log.join("\n");
            log_box(ui, &log, 150.0);
        }
    }

    fn page_game(&mut self, ui: &mut egui::Ui) {
        Self::heading(
            ui,
            "Your game",
            &format!(
                "Choose your {} disc image, or a folder with the game's files.",
                self.title
            ),
        );
        ui.horizontal(|ui| {
            if ui.add(primary("Choose disc image (.iso)...")).clicked() {
                if let Some(p) = rfd::FileDialog::new()
                    .set_title("Choose your disc image")
                    .add_filter("PS3 disc image", &["iso", "ISO"])
                    .pick_file()
                {
                    self.set_game(GameSource::Iso { path: p, key: None });
                }
            }
            if ui.add(secondary("Use a game folder...")).clicked() {
                if let Some(p) = rfd::FileDialog::new()
                    .set_title("Choose the folder that contains PS3_GAME")
                    .pick_folder()
                {
                    self.set_game(GameSource::Folder(p));
                }
            }
        });
        ui.add_space(4.0);
        let state = self.game_state.lock().unwrap().1.clone();
        let Some(src) = self.game.clone() else {
            ui.label(RichText::new("Disc images from Redump that come with a .dkey file work too: keep the .dkey next to the .iso.").small().color(MUTED));
            return;
        };
        let shown = match &src {
            GameSource::Iso { path, .. } => path.clone(),
            GameSource::Folder(p) => p.clone(),
        };
        card(ui, |ui| {
            ui.horizontal(|ui| {
                icon(
                    ui,
                    match &state {
                        GameState::Ok(_) => Icon::Ok,
                        GameState::Checking | GameState::None => Icon::Busy,
                        GameState::Problem(GameProblem::NeedsKey) => Icon::Warn,
                        GameState::Problem(_) => Icon::Bad,
                    },
                );
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 3.0;
                    match &state {
                        GameState::Ok(i) => {
                            ui.label(
                                RichText::new(format!(
                                    "{}  ·  {} ({})",
                                    i.title,
                                    self.manifest
                                        .as_ref()
                                        .map(|m| m.edition(&i.title_id).name.as_str())
                                        .unwrap_or("?"),
                                    i.title_id
                                ))
                                .strong(),
                            );
                        }
                        GameState::Checking | GameState::None => {
                            ui.label(RichText::new("Checking...").strong());
                        }
                        GameState::Problem(p) => {
                            ui.label(RichText::new(p.to_string()).strong().color(
                                if matches!(p, GameProblem::NeedsKey) {
                                    WARN
                                } else {
                                    BAD
                                },
                            ));
                        }
                    }
                    let mut sub = util::path_str(&shown);
                    if let GameState::Ok(i) = &state {
                        if i.copy_bytes > 0 {
                            sub.push_str(&format!(
                                "\n{} of game files",
                                util::human_bytes(i.copy_bytes)
                            ));
                        }
                        if i.encrypted {
                            sub.push_str("  ·  encrypted disc image, disc key OK");
                        }
                    }
                    ui.label(RichText::new(sub).small().color(MUTED));
                });
            });
            if let (
                GameState::Problem(GameProblem::NeedsKey | GameProblem::BadKey),
                GameSource::Iso { path, .. },
            ) = (&state, &src)
            {
                ui.add_space(4.0);
                if ui.add(primary("Choose disc key (.dkey)...")).clicked() {
                    let mut d = rfd::FileDialog::new()
                        .set_title("Choose the disc key for this image")
                        .add_filter("Disc key", &["dkey", "key", "txt"]);
                    if let Some(dir) = path.parent() {
                        d = d.set_directory(dir);
                    }
                    if let Some(k) = d.pick_file() {
                        self.set_game(GameSource::Iso {
                            path: path.clone(),
                            key: Some(k),
                        });
                    }
                }
            }
        });

        if let GameState::Ok(i) = &state {
            if i.needs_rpcs3 {
                if !self.rpcs3_searched {
                    self.rpcs3_searched = true;
                    if self.rpcs3.is_none() {
                        self.rpcs3 = setup::find_rpcs3();
                    }
                }
                ui.add_space(4.0);
                card(ui, |ui| {
                    ui.horizontal(|ui| {
                        let found = self.rpcs3.as_ref().map(|p| p.is_file()).unwrap_or(false);
                        icon(ui, if found { Icon::Ok } else { Icon::Warn });
                        ui.vertical(|ui| {
                            ui.spacing_mut().item_spacing.y = 3.0;
                            ui.horizontal(|ui| {
                                ui.label(RichText::new("RPCS3").strong());
                                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                                    if !found && ui.add(secondary("Download RPCS3")).clicked() {
                                        setup::open_url("https://rpcs3.net/download");
                                    }
                                    if ui.add(if found { secondary("Change...") } else { primary("Locate rpcs3.exe...") }).clicked() {
                                        if let Some(p) = rfd::FileDialog::new().set_title("Find rpcs3.exe").add_filter("RPCS3", &["exe"]).pick_file() {
                                            self.rpcs3 = Some(p);
                                        }
                                    }
                                });
                            });
                            let t = match (&self.rpcs3, found) {
                                (Some(p), true) => format!("Found: {}\nUsed once to unlock the game's program file (EBOOT.BIN).", p.display()),
                                _ => "The PS3 emulator RPCS3 is used once to unlock the game's program file (EBOOT.BIN). Install it (free), then locate rpcs3.exe.".into(),
                            };
                            ui.label(RichText::new(t).small().color(if found { MUTED } else { WARN }));
                        });
                    });
                });
            }
        }
    }

    fn page_location(&mut self, ui: &mut egui::Ui) {
        Self::heading(
            ui,
            "Install location",
            "Where should the game be built? Pick a drive with plenty of space.",
        );
        card(ui, |ui| {
            ui.label(RichText::new("Folder").strong());
            ui.horizontal(|ui| {
                ui.add(
                    egui::TextEdit::singleline(&mut self.location)
                        .desired_width(ui.available_width() - 120.0),
                );
                if ui.add(secondary("Browse...")).clicked() {
                    let mut d = rfd::FileDialog::new().set_title("Choose where to install");
                    if let Some(p) = Path::new(self.location.trim())
                        .parent()
                        .filter(|p| p.is_dir())
                    {
                        d = d.set_directory(p);
                    }
                    if let Some(p) = d.pick_folder() {
                        // An empty folder or an earlier install is used as is; otherwise a subfolder.
                        let empty = std::fs::read_dir(&p)
                            .map(|mut r| r.next().is_none())
                            .unwrap_or(true);
                        let ours = p.join("installer").join("infamous.toml").is_file();
                        self.location = util::path_str(&if empty || ours {
                            p
                        } else {
                            p.join(format!("{} PC", self.title))
                        });
                    }
                }
            });
            let game_bytes = self.game_info().map(|i| i.copy_bytes).unwrap_or(0);
            let need = setup::space_needed(self.payload_bytes, game_bytes);
            let free = util::free_space(Path::new(self.location.trim()));
            let (txt, col) = match free {
                Some(f) if f < need => (
                    format!(
                        "Needs about {}, but only {} is free on that drive.",
                        util::human_bytes(need),
                        util::human_bytes(f)
                    ),
                    BAD,
                ),
                Some(f) => (
                    format!(
                        "Needs about {}  ·  {} free",
                        util::human_bytes(need),
                        util::human_bytes(f)
                    ),
                    MUTED,
                ),
                None => (format!("Needs about {}", util::human_bytes(need)), MUTED),
            };
            ui.label(RichText::new(txt).small().color(col));
            if let Some(p) = self.location_problem() {
                ui.label(RichText::new(p).small().color(BAD));
            }
            if self.location.contains(['(', ')', '&', '%', '!', '^']) {
                ui.label(
                    RichText::new(
                        "Tip: a path without ( ) & % ! ^ avoids trouble with the build tools.",
                    )
                    .small()
                    .color(WARN),
                );
            }
        });
        card(ui, |ui| {
            ui.checkbox(&mut self.desktop, "Create a desktop shortcut");
            ui.checkbox(&mut self.start_menu, "Add to the Start menu");
        });
        ui.label(RichText::new("When you click Install, the game is copied and compiled. It runs by itself; you can leave it alone.").small().color(MUTED));
    }

    fn page_installing(&mut self, ui: &mut egui::Ui) {
        let Some(inst) = &self.installer else { return };
        let (fraction, phase, detail, done, log, secs) = {
            let p = inst.progress.lock().unwrap();
            (
                p.fraction,
                p.phase.clone(),
                p.detail.clone(),
                p.done.clone(),
                if self.show_log {
                    p.log.join("\n")
                } else {
                    String::new()
                },
                p.started.map(|s| s.elapsed().as_secs()).unwrap_or(0),
            )
        };
        match &done {
            Some(Ok(())) => {
                let dir = PathBuf::from(self.location.trim());
                setup::remember_location(&self.title, &dir);
                let added = self.adding;
                self.notice = Some(if let Some(a) = added {
                    format!("{} is added and switched on.", a.kit.name)
                } else if self.updating {
                    "The latest version is installed.".into()
                } else if self.repairing {
                    "Everything was checked and is in order.".into()
                } else {
                    "Installed. Have fun!".into()
                });
                self.open_home(dir);
                if let (Some(a), Some(s)) = (added, &mut self.game_settings) {
                    if let Err(e) = s.set_value(a.key, a.value) {
                        self.home_error = Some(e);
                    }
                }
                return;
            }
            Some(Err(e)) => {
                let stopped = e == "cancelled";
                Self::heading(
                    ui,
                    if stopped {
                        "Stopped"
                    } else {
                        "Something went wrong"
                    },
                    if self.updating {
                        "The update stopped. Nothing is lost: run the update again and it continues where it stopped."
                    } else {
                        "The installation stopped. Nothing is lost: Try again continues where it stopped."
                    },
                );
                if !stopped {
                    card(ui, |ui| {
                        ui.horizontal(|ui| {
                            icon(ui, Icon::Bad);
                            ui.vertical(|ui| ui.label(RichText::new(e).color(BAD)));
                        });
                    });
                }
            }
            None => {
                let adding;
                Self::heading(
                    ui,
                    if self.updating {
                        "Updating"
                    } else if let Some(a) = self.adding {
                        adding = format!("Adding {}", a.kit.name);
                        &adding
                    } else if self.repairing {
                        "Repairing"
                    } else {
                        "Installing"
                    },
                    &format!("Elapsed {}:{:02}", secs / 60, secs % 60),
                );
                card(ui, |ui| {
                    ui.label(
                        RichText::new(if phase.is_empty() {
                            "Starting..."
                        } else {
                            &phase
                        })
                        .strong()
                        .size(16.5),
                    );
                    ui.add(
                        egui::ProgressBar::new(fraction)
                            .fill(ACCENT)
                            .show_percentage()
                            .animate(true),
                    );
                    ui.label(
                        RichText::new(if detail.is_empty() { " " } else { &detail })
                            .small()
                            .color(MUTED),
                    );
                });
            }
        }
        ui.horizontal(|ui| {
            if ui
                .add(secondary(if self.show_log {
                    "Hide details"
                } else {
                    "Show details"
                }))
                .clicked()
            {
                self.show_log = !self.show_log;
            }
            if done.is_some() {
                if ui.add(secondary("Copy details")).clicked() {
                    let all = inst.progress.lock().unwrap().log.join("\n");
                    ui.output_mut(|o| o.copied_text = all);
                }
                if ui.add(secondary("Open folder")).clicked() {
                    setup::open_folder(Path::new(self.location.trim()));
                }
            }
        });
        if self.show_log {
            log_box(ui, &log, 230.0);
        }
        if done.is_none() {
            ui.ctx()
                .request_repaint_after(std::time::Duration::from_millis(500));
        }
    }

    // ---- the launcher --------------------------------------------------------------------

    fn error_card(ui: &mut egui::Ui, text: &str) {
        card(ui, |ui| {
            ui.horizontal(|ui| {
                icon(ui, Icon::Bad);
                ui.vertical(|ui| ui.label(RichText::new(text).color(BAD)));
            });
        });
    }

    fn page_home(&mut self, ui: &mut egui::Ui) {
        // ---- banner with the Play button ----
        let (rect, _) = ui.allocate_exact_size(
            egui::vec2(ui.available_width(), 196.0),
            egui::Sense::hover(),
        );
        let p = ui.painter_at(rect);
        p.rect_filled(rect, 12.0_f32, Color32::from_rgb(0x12, 0x1B, 0x28));
        for (dx, w, c) in [
            (0.0, 34.0_f32, Color32::from_rgb(0x15, 0x27, 0x3C)),
            (0.0, 18.0_f32, Color32::from_rgb(0x1B, 0x3C, 0x5E)),
            (0.0, 6.0_f32, ACCENT_HI),
        ] {
            p.add(egui::Shape::line(
                bolt_points(
                    egui::pos2(rect.right() - 230.0 + dx, rect.top() - 14.0),
                    224.0,
                ),
                Stroke::new(w, c),
            ));
        }
        p.rect_stroke(rect, 12.0_f32, Stroke::new(1.0_f32, CARD_EDGE));
        let ready = self.game_settings.is_some();
        let mut inner =
            ui.new_child(egui::UiBuilder::new().max_rect(rect.shrink2(egui::vec2(28.0, 26.0))));
        inner.label(RichText::new(&self.title).size(38.0).strong());
        inner.label(match &self.notice {
            Some(n) => RichText::new(n).color(OK),
            None if ready => RichText::new("Ready to play").color(MUTED),
            None => RichText::new("The installation is not finished").color(WARN),
        });
        inner.add_space(12.0);
        let text = if ready { "PLAY" } else { "FINISH INSTALLING" };
        let b = egui::Button::new(
            RichText::new(text)
                .color(Color32::from_rgb(0x05, 0x10, 0x1C))
                .strong()
                .size(20.0),
        )
        .fill(ACCENT)
        .rounding(10.0_f32);
        let enter = ready && ui.input(|i| i.key_pressed(egui::Key::Enter));
        let go = inner.add_sized([230.0, 54.0], b).clicked() || enter;
        if go {
            if ready {
                let ctx = ui.ctx().clone();
                self.play(&ctx);
            } else {
                self.repair();
                return;
            }
        }
        ui.add_space(8.0);
        if let Some(e) = &self.home_error {
            if ready {
                Self::error_card(ui, e);
            }
        }

        // ---- a new version ----
        let st = self.upd.lock().unwrap().1.clone();
        if let UpdState::Done(Ok(i)) = &st {
            if i.available {
                let mut go = false;
                card(ui, |ui| {
                    ui.horizontal(|ui| {
                        icon(ui, Icon::Warn);
                        ui.label(RichText::new("A new version is available").strong());
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            go = ui.add(primary("Update now")).clicked();
                        });
                    });
                });
                if go {
                    self.start_update();
                    return;
                }
            }
        }

        // ---- the settings at a glance ----
        let mut open = false;
        if let Some(s) = &self.game_settings {
            card(ui, |ui| {
                ui.horizontal(|ui| {
                    ui.label(RichText::new("Settings").strong());
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        open = ui.add(secondary("Change")).clicked();
                    });
                });
                ui.add_space(2.0);
                egui::Grid::new("glance")
                    .num_columns(4)
                    .spacing([22.0, 8.0])
                    .show(ui, |ui| {
                        let mut n = 0;
                        for (_, rows) in s.groups() {
                            for r in rows {
                                if ![
                                    "RES_SCALE",
                                    "UPSCALER",
                                    "FULLSCREEN",
                                    "UI_FPS_CAP",
                                    "PRESENT_VSYNC",
                                    "PS3_LANG",
                                ]
                                .contains(&r.key)
                                {
                                    continue;
                                }
                                ui.label(RichText::new(r.label).color(MUTED));
                                ui.label(r.names[s.get(r)]);
                                n += 1;
                                if n % 2 == 0 {
                                    ui.end_row();
                                }
                            }
                        }
                    });
            });
        }
        if open {
            self.page = Page::Settings;
        }
    }

    fn page_settings(&mut self, ui: &mut egui::Ui) {
        let groups = self
            .game_settings
            .as_ref()
            .map(|s| s.groups())
            .unwrap_or_default();
        self.tab = self.tab.min(groups.len().saturating_sub(1));
        let (name, rows) = groups
            .into_iter()
            .nth(self.tab)
            .unwrap_or(("Settings", Vec::new()));
        Self::heading(
            ui,
            name,
            "Saved right away, used the next time the game starts. The same settings are in the game's pause menu.",
        );
        if let Some(e) = &self.home_error {
            Self::error_card(ui, e);
        }
        let Some(s) = &mut self.game_settings else {
            ui.label(RichText::new("Finish the installation first.").color(MUTED));
            return;
        };
        let mut change: Option<(&'static launch::Row, usize)> = None;
        let mut ask = None;
        {
            card(ui, |ui| {
                for &r in &rows {
                    ui.horizontal(|ui| {
                        let l = ui.label(r.label);
                        if !r.hint.is_empty() {
                            l.on_hover_text(r.hint);
                        }
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            let cur = s.get(r);
                            let c = egui::ComboBox::from_id_salt(r.key)
                                .width(240.0)
                                .height(330.0)
                                .selected_text(r.names[cur])
                                .show_ui(ui, |ui| {
                                    for (i, n) in r.names.iter().enumerate() {
                                        let kit = s.missing_kit(r, i);
                                        let t = match kit {
                                            Some(_) => RichText::new(format!("{n}  (download)"))
                                                .color(MUTED),
                                            None => RichText::new(*n),
                                        };
                                        if ui.selectable_label(i == cur, t).clicked() && i != cur {
                                            match kit {
                                                Some(k) => ask = Some((k, r.key, r.vals[i])),
                                                None => change = Some((r, i)),
                                            }
                                        }
                                    }
                                });
                            if !r.hint.is_empty() {
                                c.response.on_hover_text(r.hint);
                            }
                        });
                    });
                }
            });
        }
        let mut r = Ok(());
        if let Some((row, i)) = change {
            r = s.set(row, i);
        }
        ui.horizontal(|ui| {
            if ui.add(secondary("Reset to defaults")).clicked() {
                s.restore_defaults(&rows);
                r = s.save();
            }
        });
        if let Err(e) = r {
            self.home_error = Some(e);
        }
        if let Some((k, key, value)) = ask {
            self.ask_for_kit(k, key, value);
        }
        ui.add_space(8.0);
    }

    fn page_mods(&mut self, ui: &mut egui::Ui) {
        Self::heading(
            ui,
            "Mods",
            "Picture mods made for the PS3 game: other buttons, HUD colours, clothes. Used the next time the game starts.",
        );
        let Some(s) = &mut self.game_settings else {
            ui.label(RichText::new("Finish the installation first.").color(MUTED));
            return;
        };
        let exe = s.launch.exe.clone();
        let Some(dir) = mods::folder(&exe) else {
            return;
        };
        let busy = {
            let mut j = self.mods_job.lock().unwrap();
            if let ModsJob::Done(r) = &*j {
                self.mods_note = Some(r.clone());
                self.mods = None;
                *j = ModsJob::Idle;
            }
            matches!(*j, ModsJob::Busy)
        };
        let mut add: Vec<PathBuf> = Vec::new();
        ui.horizontal(|ui| {
            if ui.add_enabled(!busy, primary("Add a mod...")).clicked() {
                add = rfd::FileDialog::new()
                    .set_title("Choose the downloaded mod")
                    .add_filter("Mods", &["zip", "7z", "rar"])
                    .pick_files()
                    .unwrap_or_default();
            }
            if ui.add(secondary("Open mods folder")).clicked() {
                match std::fs::create_dir_all(&dir) {
                    Ok(()) => setup::open_folder(&dir),
                    Err(e) => {
                        self.mods_note =
                            Some(Err(format!("Could not create {}: {e}", dir.display())))
                    }
                }
            }
            let r = ui
                .add_enabled(!busy, secondary("Refresh"))
                .on_hover_text("Look into the mods folder again");
            if r.clicked() {
                let f = mods::find(&exe);
                let n = f.mods.len();
                self.mods_note = Some(Ok(match n {
                    1 => "Refreshed: 1 mod found.".into(),
                    _ => format!("Refreshed: {n} mods found."),
                }));
                self.mods = Some(f);
            }
            if busy {
                icon(ui, Icon::Busy);
                ui.label(RichText::new("Adding...").color(MUTED));
            }
        });
        match &self.mods_note {
            Some(Ok(t)) => {
                ui.label(RichText::new(t).color(OK));
            }
            Some(Err(t)) => Self::error_card(ui, t),
            None => {}
        }
        let f = self.mods.get_or_insert_with(|| mods::find(&exe));
        let mut change = None;
        card(ui, |ui| {
            if f.mods.is_empty() {
                ui.label(RichText::new("No mods yet").strong());
                ui.label(
                    RichText::new("Press Add a mod and choose the file you downloaded. Or unpack it into the mods folder yourself and press Refresh.")
                        .color(MUTED),
                );
            }
            for m in &f.mods {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 2.0;
                        ui.set_max_width(ui.available_width() - 70.0);
                        ui.add(egui::Label::new(RichText::new(&m.name).strong()).truncate());
                        let n = m.pictures;
                        let t = if n == 1 {
                            "1 picture".into()
                        } else {
                            format!("{n} pictures")
                        };
                        ui.label(RichText::new(t).small().color(MUTED));
                    });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        let on = s.mod_on(&m.key);
                        if switch(ui, on, &m.name) {
                            change = Some((m.key.clone(), !on));
                        }
                    });
                });
            }
        });
        if !f.packed.is_empty() || !f.unusable.is_empty() {
            card(ui, |ui| {
                ui.label(
                    RichText::new("Also in the mods folder")
                        .strong()
                        .color(ACCENT_HI),
                );
                for p in &f.packed {
                    ui.horizontal(|ui| {
                        ui.vertical(|ui| {
                            ui.spacing_mut().item_spacing.y = 2.0;
                            ui.set_max_width(ui.available_width() - 130.0);
                            let n = p.file_name().unwrap_or_default().to_string_lossy();
                            ui.add(egui::Label::new(RichText::new(n)).truncate());
                            ui.label(RichText::new("Still packed").small().color(WARN));
                        });
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            if ui.add_enabled(!busy, secondary("Unpack")).clicked() {
                                add.push(p.clone());
                            }
                        });
                    });
                }
                for (n, why) in &f.unusable {
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 2.0;
                        ui.add(egui::Label::new(RichText::new(n)).truncate());
                        ui.label(RichText::new(*why).small().color(MUTED));
                    });
                }
            });
        }
        ui.label(
            RichText::new("If two mods change the same picture, the upper one is shown. The switches are also in the game's settings (F12), where you see the change right away. Mods with new models or other game files do not work.")
                .small()
                .color(MUTED),
        );
        if let Some((key, on)) = change {
            if let Err(e) = s.set_mod(&key, on) {
                self.mods_note = Some(Err(e));
            }
        }
        if !add.is_empty() {
            *self.mods_job.lock().unwrap() = ModsJob::Busy;
            self.mods_note = None;
            let (job, rp) = (self.mods_job.clone(), self.repaint.clone());
            std::thread::spawn(move || {
                let n = add.len();
                let bad: Vec<String> = add
                    .iter()
                    .filter_map(|a| mods::add(&dir, a).err())
                    .collect();
                *job.lock().unwrap() = ModsJob::Done(match (bad.is_empty(), n) {
                    (true, 1) => Ok("Added.".into()),
                    (true, _) => Ok(format!("{n} mods added.")),
                    _ => Err(bad.join("\n")),
                });
                rp();
            });
        }
        ui.add_space(8.0);
    }

    fn page_saves(&mut self, ui: &mut egui::Ui) {
        if std::mem::take(&mut self.saves_top) {
            ui.scroll_to_cursor(Some(egui::Align::TOP));
        }
        Self::heading(
            ui,
            "Saves",
            "Back up your saves, go back to an earlier one, or copy them from another install.",
        );
        let Some(s) = &self.game_settings else {
            ui.label(RichText::new("Finish the installation first.").color(MUTED));
            return;
        };
        let exe = s.launch.exe.clone();
        let root = s.launch.env_value("SAVEDATA_ROOT");
        let f = saves::Folders::new(&s.launch.cwd, root.as_deref());
        let p = self.saves.get_or_insert_with(|| SavesPage {
            saves: saves::list(&f.saves),
            backups: saves::backups(&f),
            confirm: None,
        });
        // What the player asked for; done after drawing.
        let mut result: Option<Result<String, String>> = None;
        let mut reload = false;
        const RUNNING: &str = "The game is running. Close it first, otherwise it could write the save at the same moment.";
        ui.horizontal(|ui| {
            if ui
                .add_enabled(!p.saves.is_empty(), primary("Back up now"))
                .clicked()
            {
                result = Some(if saves::running(&exe) {
                    Err(RUNNING.into())
                } else {
                    saves::backup(&f, false).map(|_| "Backed up.".to_string())
                });
            }
            if ui
                .add(secondary("Copy from another install..."))
                .on_hover_text("Choose the folder of another install of this port, or a backup")
                .clicked()
            {
                if let Some(d) = rfd::FileDialog::new()
                    .set_title("Choose the other install's folder")
                    .pick_folder()
                {
                    match saves::look_in(&d) {
                        Some(from) => {
                            p.confirm = Some((from, format!("the saves from {}", d.display())));
                            self.saves_note = None;
                        }
                        None => {
                            result = Some(Err(format!(
                                "There are no saves of this port in {}.",
                                d.display()
                            )))
                        }
                    }
                }
            }
            if ui.add(secondary("Open folder")).clicked() {
                match std::fs::create_dir_all(&f.saves) {
                    Ok(()) => setup::open_folder(&f.saves),
                    Err(e) => {
                        result = Some(Err(format!("Could not open {}: {e}", f.saves.display())))
                    }
                }
            }
            if ui.add(secondary("Refresh")).clicked() {
                reload = true;
                self.saves_note = None;
            }
        });
        match &self.saves_note {
            Some(Ok(t)) => {
                ui.label(RichText::new(t).color(OK));
            }
            Some(Err(t)) => Self::error_card(ui, t),
            None => {}
        }
        let mut answer = None;
        if let Some((from, what)) = &p.confirm {
            let new = saves::list(from);
            card(ui, |ui| {
                ui.horizontal(|ui| {
                    icon(ui, Icon::Warn);
                    ui.label(RichText::new(format!("Use {what}?")).strong());
                });
                for s in &new {
                    let now = p.saves.iter().find(|c| c.slot == s.slot);
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 2.0;
                        ui.label(save_name(s));
                        let t = match now {
                            Some(n) => format!("replaces {}", save_name(n)),
                            None => "replaces nothing, this slot is empty now".into(),
                        };
                        ui.label(RichText::new(t).small().color(MUTED));
                    });
                }
                ui.label(
                    RichText::new("Your current saves are backed up first.")
                        .small()
                        .color(MUTED),
                );
                ui.horizontal(|ui| {
                    if ui.add(primary("Yes, use them")).clicked() {
                        answer = Some(true);
                    }
                    if ui.add(secondary("Cancel")).clicked() {
                        answer = Some(false);
                    }
                });
            });
        }
        if let Some(yes) = answer {
            let (from, _) = p.confirm.take().unwrap_or_default();
            if yes {
                result = Some(if saves::running(&exe) {
                    Err(RUNNING.into())
                } else {
                    saves::put(&f, &from).map(|n| match n {
                        1 => "1 save is in place. The ones from before are in the backups below.".into(),
                        n => format!("{n} saves are in place. The ones from before are in the backups below."),
                    })
                });
            }
        }

        card(ui, |ui| {
            ui.label(RichText::new("Your saves").strong().color(ACCENT_HI));
            if p.saves.is_empty() {
                ui.label(
                    RichText::new("No saves yet. The game saves by itself while you play.")
                        .color(MUTED),
                );
            }
            for s in &p.saves {
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 2.0;
                    ui.horizontal(|ui| {
                        ui.label(RichText::new(&s.title).strong());
                        if s.auto {
                            ui.label(RichText::new("Autosave").small().color(MUTED));
                        }
                        ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                            ui.label(
                                RichText::new(s.when.map(saves::date).unwrap_or_default())
                                    .small()
                                    .color(MUTED),
                            );
                        });
                    });
                    ui.label(RichText::new(s.details.join(", ")).small().color(MUTED));
                });
            }
        });
        card(ui, |ui| {
            ui.label(RichText::new("Backups").strong().color(ACCENT_HI));
            if p.backups.is_empty() {
                ui.label(RichText::new("No backups yet.").color(MUTED));
            }
            for b in &p.backups {
                ui.horizontal(|ui| {
                    ui.vertical(|ui| {
                        ui.spacing_mut().item_spacing.y = 2.0;
                        ui.set_max_width(ui.available_width() - 130.0);
                        ui.horizontal(|ui| {
                            ui.label(RichText::new(&b.when).strong());
                            if b.automatic {
                                ui.label(
                                    RichText::new("made before saves were replaced")
                                        .small()
                                        .color(MUTED),
                                );
                            }
                        });
                        for s in &b.saves {
                            ui.label(RichText::new(save_name(s)).small().color(MUTED));
                        }
                    });
                    ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                        if ui.add(secondary("Restore")).clicked() {
                            p.confirm = Some((b.path.clone(), format!("the backup of {}", b.when)));
                            self.saves_note = None;
                            self.saves_top = true;
                        }
                    });
                });
            }
        });
        if let Some(r) = result {
            self.saves_note = Some(r);
            self.saves_top = true;
            reload = true;
        }
        if reload {
            self.saves = None;
        }
        ui.add_space(8.0);
    }

    fn page_manage(&mut self, ui: &mut egui::Ui) {
        Self::heading(ui, "Updates", "Keep the game up to date, or repair it.");
        self.update_card(ui);
        if self.page != Page::Manage {
            return; // an update was started
        }
        let mut repair = false;
        card(ui, |ui| {
            ui.horizontal(|ui| {
                ui.vertical(|ui| {
                    ui.spacing_mut().item_spacing.y = 3.0;
                    ui.set_max_width(ui.available_width() - 130.0);
                    ui.label(RichText::new("Repair").strong());
                    ui.label(
                        RichText::new("Checks the game code and builds what is missing or damaged again. Saves and settings stay.")
                            .small()
                            .color(MUTED),
                    );
                });
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    repair = ui.add(secondary("Repair")).clicked();
                });
            });
        });
        let mut fresh = false;
        ui.horizontal(|ui| {
            if ui.add(secondary("Open install folder")).clicked() {
                if let Some(d) = &self.home {
                    setup::open_folder(d);
                }
            }
            if let Some(r) = &self.update_repo {
                if ui.add(secondary("Project page")).clicked() {
                    setup::open_url(&format!("https://github.com/{r}"));
                }
            }
            if ui.add(secondary("Install somewhere else...")).clicked() {
                fresh = true;
            }
        });
        if repair {
            self.repair();
        } else if fresh {
            self.location = util::path_str(&setup::default_location(
                &self.title,
                self.update_repo.as_deref(),
            ));
            self.page = Page::Welcome;
        }
    }
}

/// "13. Nemesis Revealed (autosave), 25 Dec 2026, 03:29"
fn save_name(s: &saves::Save) -> String {
    let auto = if s.auto { " (autosave)" } else { "" };
    let when = s.when.map(saves::date).unwrap_or_default();
    format!("{}{auto}, {when}", s.title)
}

fn log_box(ui: &mut egui::Ui, text: &str, h: f32) {
    egui::Frame::none()
        .fill(Color32::from_rgb(0x0B, 0x0D, 0x12))
        .stroke(Stroke::new(1.0_f32, CARD_EDGE))
        .rounding(8.0_f32)
        .inner_margin(10.0_f32)
        .show(ui, |ui| {
            egui::ScrollArea::vertical()
                .max_height(h)
                .stick_to_bottom(true)
                .auto_shrink([false, false])
                .show(ui, |ui| {
                    ui.label(
                        RichText::new(text)
                            .monospace()
                            .color(Color32::from_rgb(0xB8, 0xC2, 0xCF)),
                    );
                });
        });
}

impl eframe::App for App {
    #[cfg(feature = "shots")]
    fn raw_input_hook(&mut self, _ctx: &egui::Context, raw: &mut egui::RawInput) {
        test_click(raw);
    }

    fn update(&mut self, ctx: &egui::Context, _frame: &mut eframe::Frame) {
        #[cfg(feature = "shots")]
        test_shot(ctx);
        if let Some(f) = self.features.lock().unwrap().take() {
            if let Some(s) = &mut self.game_settings {
                s.set_features(f);
            }
        }

        // ---- sidebar ----
        egui::SidePanel::left("side")
            .exact_width(232.0)
            .resizable(false)
            .frame(egui::Frame::none().fill(SIDE).inner_margin(egui::Margin {
                left: 26.0,
                right: 18.0,
                top: 30.0,
                bottom: 20.0,
            }))
            .show(ctx, |ui| {
                let (rect, _) =
                    ui.allocate_exact_size(egui::vec2(44.0, 44.0), egui::Sense::hover());
                ui.painter()
                    .rect_filled(rect, 10.0_f32, Color32::from_rgb(0x14, 0x1A, 0x24));
                ui.painter().add(egui::Shape::line(
                    bolt_points(rect.min + egui::vec2(6.0, 6.0), 32.0),
                    Stroke::new(4.5_f32, ACCENT_HI),
                ));
                ui.add_space(4.0);
                ui.scope(|ui| {
                    ui.spacing_mut().item_spacing.y = 0.0;
                    ui.label(RichText::new(&self.title).size(28.0).strong());
                    ui.label(RichText::new("FOR PC").size(12.0).color(ACCENT_HI).strong());
                });
                ui.add_space(28.0);
                let launcher = self.page <= Page::Manage
                    || (self.page == Page::Installing && (self.updating || self.repairing));
                if launcher {
                    ui.spacing_mut().item_spacing.y = 4.0;
                    let busy = self.page == Page::Installing;
                    let on = if busy { Page::Manage } else { self.page };
                    for (p, name) in MENU {
                        if self.settings_only && matches!(p, Page::Home | Page::Manage) {
                            continue;
                        }
                        let t = RichText::new(name).size(16.0);
                        let b =
                            egui::Button::new(if p == on { t.strong() } else { t.color(MUTED) })
                                .fill(if p == on { CARD } else { SIDE })
                                .stroke(Stroke::NONE)
                                .rounding(8.0_f32)
                                .min_size(egui::vec2(ui.available_width(), 38.0));
                        if ui.add_enabled(!busy, b).clicked() {
                            if p == Page::Mods && self.page != p {
                                self.mods = None; // look again
                                self.mods_note = None;
                            }
                            if p == Page::Saves && self.page != p {
                                self.saves = None;
                                self.saves_note = None;
                            }
                            self.page = p;
                        }
                        // Settings opens into its groups.
                        if p == Page::Settings && on == p {
                            let names: Vec<&str> = match &self.game_settings {
                                Some(s) => s.groups().iter().map(|g| g.0).collect(),
                                None => Vec::new(),
                            };
                            ui.scope(|ui| {
                                ui.spacing_mut().item_spacing.y = 2.0;
                                ui.spacing_mut().interact_size.y = 26.0;
                                ui.spacing_mut().button_padding.y = 3.0;
                                let sub = egui::Frame::none().inner_margin(egui::Margin {
                                    left: 16.0,
                                    ..Default::default()
                                });
                                for (i, n) in names.into_iter().enumerate() {
                                    sub.show(ui, |ui| {
                                        let sel = i == self.tab;
                                        let t = RichText::new(n).size(14.5);
                                        let b = egui::Button::new(if sel {
                                            t.color(ACCENT_HI)
                                        } else {
                                            t.color(MUTED)
                                        })
                                        .fill(SIDE)
                                        .stroke(Stroke::NONE)
                                        .rounding(6.0_f32)
                                        .min_size(egui::vec2(ui.available_width(), 26.0));
                                        let r = ui.add(b);
                                        if sel {
                                            let l = r.rect.left();
                                            ui.painter().line_segment(
                                                [
                                                    egui::pos2(l, r.rect.top() + 4.0),
                                                    egui::pos2(l, r.rect.bottom() - 4.0),
                                                ],
                                                Stroke::new(2.0_f32, ACCENT),
                                            );
                                        }
                                        if r.clicked() {
                                            self.tab = i;
                                        }
                                    });
                                }
                            });
                        }
                    }
                }
                for (p, name) in PAGES {
                    if launcher {
                        break;
                    }
                    ui.horizontal(|ui| {
                        let (r, _) =
                            ui.allocate_exact_size(egui::vec2(18.0, 18.0), egui::Sense::hover());
                        let c = r.center();
                        let pt = ui.painter();
                        if p < self.page {
                            pt.circle_filled(c, 8.0, ACCENT.linear_multiply(0.35));
                            let s = Stroke::new(2.0_f32, ACCENT_HI);
                            pt.line_segment(
                                [c + egui::vec2(-3.5, 0.3), c + egui::vec2(-1.0, 2.8)],
                                s,
                            );
                            pt.line_segment(
                                [c + egui::vec2(-1.0, 2.8), c + egui::vec2(3.8, -2.6)],
                                s,
                            );
                        } else if p == self.page {
                            pt.circle_filled(c, 8.0, ACCENT);
                            pt.circle_filled(c, 3.0, SIDE);
                        } else {
                            pt.circle_stroke(
                                c,
                                7.0,
                                Stroke::new(1.5_f32, Color32::from_rgb(0x3A, 0x42, 0x4E)),
                            );
                        }
                        let t = RichText::new(name).size(15.0);
                        ui.label(if p == self.page {
                            t.strong().color(TEXT)
                        } else if p < self.page {
                            t.color(Color32::from_rgb(0xB6, 0xC0, 0xCC))
                        } else {
                            t.color(MUTED)
                        });
                    });
                    ui.add_space(2.0);
                }
                ui.with_layout(egui::Layout::bottom_up(egui::Align::Min), |ui| {
                    ui.label(
                        RichText::new(
                            "Fan-made PC port. Not affiliated with Sony or Sucker Punch.",
                        )
                        .size(11.0)
                        .color(Color32::from_rgb(0x5C, 0x66, 0x73)),
                    );
                });
            });

        // ---- navigation bar ----
        egui::TopBottomPanel::bottom("nav")
            .exact_height(if self.page == Page::Home { 0.0 } else { 70.0 })
            .frame(
                egui::Frame::none()
                    .fill(BG)
                    .inner_margin(egui::Margin {
                        left: 30.0,
                        right: 30.0,
                        top: 14.0,
                        bottom: 16.0,
                    })
                    .stroke(Stroke::new(1.0_f32, Color32::from_rgb(0x1C, 0x22, 0x2B))),
            )
            .show(ctx, |ui| {
                ui.with_layout(egui::Layout::right_to_left(egui::Align::Center), |ui| {
                    match self.page {
                        Page::Home => {}
                        Page::Settings | Page::Mods | Page::Saves | Page::Manage => {
                            if self.game_settings.is_some() && ui.add(primary("Play")).clicked() {
                                self.play(ctx);
                            }
                        }
                        Page::Welcome | Page::Requirements | Page::Game => {
                            if ui
                                .add_enabled(self.can_continue(), primary("Next"))
                                .clicked()
                            {
                                self.page = match self.page {
                                    Page::Welcome => Page::Requirements,
                                    Page::Requirements => Page::Game,
                                    _ => Page::Location,
                                };
                            }
                        }
                        Page::Location => {
                            if ui
                                .add_enabled(self.can_continue(), primary("Install"))
                                .clicked()
                            {
                                self.start_install();
                            }
                        }
                        Page::Installing => {
                            let done = self
                                .installer
                                .as_ref()
                                .and_then(|i| i.progress.lock().unwrap().done.clone());
                            match done {
                                Some(Err(_)) => {
                                    if ui.add(primary("Try again")).clicked() {
                                        if self.updating {
                                            self.start_update();
                                        } else if self.repairing {
                                            self.repair();
                                        } else {
                                            self.start_install();
                                        }
                                    }
                                    if ui.add(secondary("Back")).clicked() {
                                        if self.updating || self.repairing {
                                            if let Some(d) = self.home.clone() {
                                                self.open_home(d);
                                            }
                                        } else {
                                            self.page = Page::Location;
                                        }
                                    }
                                }
                                _ => {
                                    let label = if self.confirm_cancel {
                                        "Click again to stop"
                                    } else {
                                        "Cancel"
                                    };
                                    if ui.add(secondary(label)).clicked() {
                                        if self.confirm_cancel {
                                            if let Some(i) = &self.installer {
                                                i.stop();
                                            }
                                        } else {
                                            self.confirm_cancel = true;
                                        }
                                    }
                                }
                            }
                        }
                    }
                    if self.page == Page::Welcome
                        && self.home.is_some()
                        && ui.add(secondary("Back")).clicked()
                    {
                        if let Some(d) = self.home.clone() {
                            self.open_home(d);
                        }
                    }
                    if matches!(self.page, Page::Requirements | Page::Game | Page::Location)
                        && ui.add(secondary("Back")).clicked()
                    {
                        self.page = match self.page {
                            Page::Requirements => Page::Welcome,
                            Page::Game => Page::Requirements,
                            _ => Page::Game,
                        };
                    }
                });
            });

        // ---- page ----
        egui::CentralPanel::default()
            .frame(egui::Frame::none().fill(BG).inner_margin(egui::Margin {
                left: 34.0,
                right: 34.0,
                top: 30.0,
                bottom: 10.0,
            }))
            .show(ctx, |ui| {
                egui::ScrollArea::vertical()
                    .auto_shrink([false, false])
                    .show(ui, |ui| match self.page {
                        Page::Home => self.page_home(ui),
                        Page::Settings => self.page_settings(ui),
                        Page::Mods => self.page_mods(ui),
                        Page::Saves => self.page_saves(ui),
                        Page::Manage => self.page_manage(ui),
                        Page::Welcome => self.page_welcome(ui),
                        Page::Requirements => self.page_requirements(ui),
                        Page::Game => self.page_game(ui),
                        Page::Location => self.page_location(ui),
                        Page::Installing => self.page_installing(ui),
                    });
            });

        self.kit_question(ctx);

        // Keep spinners moving while something runs in the background.
        let busy = {
            let r = self.reqs.lock().unwrap();
            matches!(r.python, Check::Checking | Check::Installing(_))
                || matches!(r.tools, Check::Checking | Check::Installing(_))
        } || matches!(self.game_state.lock().unwrap().1, GameState::Checking);
        if busy {
            ctx.request_repaint_after(std::time::Duration::from_millis(60));
        }
    }
}

impl Drop for App {
    fn drop(&mut self) {
        if let Some(i) = &self.installer {
            if i.progress.lock().unwrap().done.is_none() {
                i.stop();
            }
        }
    }
}

/// See the `shots` feature in Cargo.toml.
#[cfg(feature = "shots")]
fn test_shot(ctx: &egui::Context) {
    let Ok(out) = std::env::var("INFAMOUS_UI_SHOT") else {
        return;
    };
    ctx.request_repaint_after(std::time::Duration::from_millis(50));
    if std::fs::remove_file(format!("{out}.req")).is_ok() {
        ctx.send_viewport_cmd(egui::ViewportCommand::Screenshot);
    }
    let img = ctx.input(|i| {
        i.raw.events.iter().find_map(|e| match e {
            egui::Event::Screenshot { image, .. } => Some(image.clone()),
            _ => None,
        })
    });
    if let Some(img) = img {
        let mut d = format!("P6 {} {} 255\n", img.size[0], img.size[1]).into_bytes();
        d.extend(img.pixels.iter().flat_map(|p| [p.r(), p.g(), p.b()]));
        let _ = std::fs::write(&out, d);
    }
}

/// Tests only: "x y" (in points) in the file named by INFAMOUS_UI_SHOT + ".click" is a click there.
#[cfg(feature = "shots")]
fn test_click(raw: &mut egui::RawInput) {
    let Ok(out) = std::env::var("INFAMOUS_UI_SHOT") else {
        return;
    };
    let file = format!("{out}.click");
    let Ok(t) = std::fs::read_to_string(&file) else {
        return;
    };
    let mut it = t.split_whitespace().filter_map(|v| v.parse::<f32>().ok());
    let (Some(x), Some(y)) = (it.next(), it.next()) else {
        return;
    };
    let _ = std::fs::remove_file(&file);
    let pos = egui::pos2(x, y);
    raw.events.push(egui::Event::PointerMoved(pos));
    for pressed in [true, false] {
        raw.events.push(egui::Event::PointerButton {
            pos,
            button: egui::PointerButton::Primary,
            pressed,
            modifiers: Default::default(),
        });
    }
}

fn message(text: &str) {
    #[cfg(windows)]
    {
        #[link(name = "user32")]
        extern "system" {
            fn MessageBoxW(
                hwnd: *mut core::ffi::c_void,
                text: *const u16,
                caption: *const u16,
                kind: u32,
            ) -> i32;
        }
        let w = |s: &str| s.encode_utf16().chain(Some(0)).collect::<Vec<u16>>();
        let (t, c) = (w(text), w("inFamous"));
        // SAFETY: both strings are NUL-terminated UTF-16; MB_OK | MB_ICONERROR.
        unsafe { MessageBoxW(core::ptr::null_mut(), t.as_ptr(), c.as_ptr(), 0x10) };
    }
    #[cfg(not(windows))]
    eprintln!("{text}");
}

fn fail(text: &str) -> ! {
    message(text);
    std::process::exit(1);
}

fn main() -> eframe::Result<()> {
    let argv: Vec<String> = std::env::args().skip(1).collect();
    let start = if argv.iter().any(|a| a == "--settings-only") {
        Start::Settings(launch::Launch::from_args(&argv).unwrap_or_else(|e| fail(&e)))
    } else {
        Start::Normal
    };
    if argv.iter().any(|a| a == "--play" || a == "-play") {
        let r = setup::installed_location("inFamous", None)
            .ok_or_else(|| "The game is not installed yet.".to_string())
            .and_then(|d| launch::Launch::load(&d))
            .and_then(|l| l.start());
        if let Err(e) = r {
            fail(&e);
        }
        return Ok(());
    }
    let settings_only = matches!(start, Start::Settings(_));
    let options = eframe::NativeOptions {
        viewport: egui::ViewportBuilder::default()
            .with_inner_size([900.0, 600.0])
            .with_min_inner_size([820.0, 560.0])
            .with_title("inFamous")
            .with_icon(window_icon()),
        centered: true,
        ..Default::default()
    };
    // Tests keep the window off the screen, so it is in nobody's way.
    #[cfg(feature = "shots")]
    let options = if std::env::var_os("INFAMOUS_UI_SHOT").is_some() {
        eframe::NativeOptions {
            viewport: options
                .viewport
                .with_position([-4000.0, -4000.0])
                .with_active(false)
                .with_taskbar(false),
            centered: false,
            ..Default::default()
        }
    } else {
        options
    };
    let r = eframe::run_native(
        "inFamous",
        options,
        Box::new(|cc| Ok(Box::new(App::new(cc, start)))),
    );
    if settings_only {
        std::process::exit(1); // closed without Play
    }
    r
}
