//! HTTP config page for MQTT settings. Values persist in NVS (namespace `mqtt`).

use alloc::string::String;
use esp_nvs::error::Error as NvsError;
use esp_nvs::{Key, Nvs};

/// NVS namespace for MQTT (max 15 chars).
const NS_MQTT: &str = "mqtt";

const KEY_HOST: &str = "host";
const KEY_PORT: &str = "port";
const KEY_USER: &str = "user";
const KEY_PASS: &str = "pass";
const KEY_CID: &str = "cid";
const KEY_TLS: &str = "tls";

/// MQTT configuration stored in NVS.
#[derive(Clone, Debug)]
pub struct MqttConfig {
    pub host: heapless::String<64>,
    pub port: u16,
    pub user: heapless::String<32>,
    pub password: heapless::String<64>,
    pub client_id: heapless::String<32>,
    pub use_tls: bool,
}

impl Default for MqttConfig {
    fn default() -> Self {
        Self {
            host: heapless::String::new(),
            port: 1883,
            user: heapless::String::new(),
            password: heapless::String::new(),
            client_id: heapless::String::new(),
            use_tls: false,
        }
    }
}

fn ns_key() -> Key {
    Key::from_str(NS_MQTT)
}

/// Load MQTT config from NVS. Returns `None` if namespace/keys are missing.
pub fn load_mqtt_config<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
) -> Result<Option<MqttConfig>, NvsError> {
    let ns = ns_key();
    let host: String = match nvs.get(&ns, &Key::from_str(KEY_HOST)) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) | Err(NvsError::NamespaceNotFound) => return Ok(None),
        Err(e) => return Err(e),
    };
    let port_s: String = match nvs.get(&ns, &Key::from_str(KEY_PORT)) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) => return Ok(None),
        Err(e) => return Err(e),
    };
    let user: String = match nvs.get(&ns, &Key::from_str(KEY_USER)) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) => String::new(),
        Err(e) => return Err(e),
    };
    let pass: String = match nvs.get(&ns, &Key::from_str(KEY_PASS)) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) => String::new(),
        Err(e) => return Err(e),
    };
    let cid: String = match nvs.get(&ns, &Key::from_str(KEY_CID)) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) => String::new(),
        Err(e) => return Err(e),
    };
    let tls_s: String = match nvs.get(&ns, &Key::from_str(KEY_TLS)) {
        Ok(s) => s,
        Err(NvsError::KeyNotFound) => String::from("0"),
        Err(e) => return Err(e),
    };

    let port: u16 = port_s.parse().unwrap_or(1883);
    let use_tls = tls_s == "1" || tls_s.eq_ignore_ascii_case("true");

    let mut cfg = MqttConfig::default();
    if cfg.host.push_str(host.as_str()).is_err() {
        return Ok(None);
    }
    cfg.port = port;
    let _ = cfg.user.push_str(user.as_str());
    let _ = cfg.password.push_str(pass.as_str());
    let _ = cfg.client_id.push_str(cid.as_str());
    cfg.use_tls = use_tls;

    Ok(Some(cfg))
}

/// Save MQTT config to NVS.
pub fn save_mqtt_config<T: esp_nvs::platform::Platform>(
    nvs: &mut Nvs<T>,
    config: &MqttConfig,
) -> Result<(), NvsError> {
    let ns = ns_key();
    nvs.set(&ns, &Key::from_str(KEY_HOST), config.host.as_str())?;
    let port_s = alloc::format!("{}", config.port);
    nvs.set(&ns, &Key::from_str(KEY_PORT), port_s.as_str())?;
    nvs.set(&ns, &Key::from_str(KEY_USER), config.user.as_str())?;
    nvs.set(&ns, &Key::from_str(KEY_PASS), config.password.as_str())?;
    nvs.set(&ns, &Key::from_str(KEY_CID), config.client_id.as_str())?;
    let tls_s = if config.use_tls { "1" } else { "0" };
    nvs.set(&ns, &Key::from_str(KEY_TLS), tls_s)?;
    log::info!("MQTT config saved to NVS");
    Ok(())
}

/// MQTT form (static). Submitted fields: host, port, user, password, client_id, tls.
pub const CONFIG_PAGE_HTML: &str = r#"<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>DualKey · MQTT</title>
<style>
:root { color-scheme: light dark; --border: #c8ccd0; --muted: #5c6370; --accent: #2a6fdb; }
@media (prefers-color-scheme: dark) {
  :root { --border: #3d4450; --muted: #9aa0a8; --accent: #5b9cff; }
}
* { box-sizing: border-box; }
body {
  font-family: system-ui, -apple-system, "Segoe UI", Roboto, Ubuntu, sans-serif;
  line-height: 1.45;
  margin: 0;
  padding: 1.5rem 1rem 2.5rem;
  background: #f4f5f7;
  color: #1a1d21;
}
@media (prefers-color-scheme: dark) {
  body { background: #1e2128; color: #e8eaed; }
}
main {
  max-width: 26rem;
  margin: 0 auto;
  background: #fff;
  border: 1px solid var(--border);
  border-radius: 10px;
  padding: 1.35rem 1.25rem 1.5rem;
  box-shadow: 0 1px 3px rgba(0,0,0,.06);
}
@media (prefers-color-scheme: dark) {
  main { background: #282c34; box-shadow: 0 1px 4px rgba(0,0,0,.35); }
}
h1 { font-size: 1.2rem; font-weight: 600; margin: 0 0 .35rem; letter-spacing: -.02em; }
.lead { margin: 0 0 1.15rem; font-size: .9rem; color: var(--muted); }
form { margin: 0; }
.row {
  display: grid;
  grid-template-columns: 6.75rem minmax(0, 1fr);
  gap: .5rem .85rem;
  align-items: center;
  margin-bottom: .8rem;
}
.row label {
  margin: 0;
  font-size: .875rem;
  font-weight: 500;
  text-align: right;
  padding-right: .15rem;
  color: var(--muted);
}
.row input[type="text"],
.row input[type="number"],
.row input[type="password"] {
  width: 100%;
  margin: 0;
  padding: .45rem .55rem;
  font-size: .9rem;
  border: 1px solid var(--border);
  border-radius: 6px;
  background: transparent;
  color: inherit;
}
.row input:focus {
  outline: 2px solid var(--accent);
  outline-offset: 1px;
  border-color: var(--accent);
}
.row-check {
  display: grid;
  grid-template-columns: 6.75rem minmax(0, 1fr);
  gap: .5rem .85rem;
  align-items: center;
  margin: .35rem 0 1rem;
}
.row-check label {
  grid-column: 2;
  margin: 0;
  font-size: .875rem;
  font-weight: 500;
  display: flex;
  align-items: center;
  gap: .5rem;
  cursor: pointer;
}
.row-check input[type="checkbox"] { width: 1rem; height: 1rem; accent-color: var(--accent); }
.actions {
  display: flex;
  justify-content: flex-end;
  margin-top: .25rem;
  padding-top: .15rem;
}
button[type="submit"] {
  padding: .5rem 1.15rem;
  font-size: .9rem;
  font-weight: 600;
  border: none;
  border-radius: 6px;
  background: var(--accent);
  color: #fff;
  cursor: pointer;
}
button[type="submit"]:hover { filter: brightness(1.06); }
button[type="submit"]:active { transform: translateY(1px); }
@media (max-width: 22rem) {
  .row, .row-check { grid-template-columns: 1fr; }
  .row label { text-align: left; padding-right: 0; }
  .row-check label { grid-column: 1; }
}
</style>
</head>
<body>
<main>
<h1>MQTT configuration</h1>
<p class="lead">Broker settings are saved on this device.</p>
<form method="post" action="/mqtt" autocomplete="off">
  <div class="row"><label for="host">Host</label><input id="host" name="host" type="text" maxlength="64" required placeholder="192.168.1.10"></div>
  <div class="row"><label for="port">Port</label><input id="port" name="port" type="number" value="1883" min="1" max="65535"></div>
  <div class="row"><label for="user">User</label><input id="user" name="user" type="text" maxlength="32" placeholder="optional"></div>
  <div class="row"><label for="password">Password</label><input id="password" name="password" type="password" maxlength="64" placeholder="optional"></div>
  <div class="row"><label for="client_id">Client ID</label><input id="client_id" name="client_id" type="text" maxlength="32" placeholder="optional"></div>
  <div class="row-check"><span aria-hidden="true"></span><label><input name="tls" type="checkbox" value="1"> Use TLS (MQTTS)</label></div>
  <div class="actions"><button type="submit">Save</button></div>
</form>
</main>
</body>
</html>"#;

pub const CONFIG_SAVED_HTML: &str = r#"<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Saved · DualKey</title>
<style>
:root { color-scheme: light dark; --border: #c8ccd0; --accent: #2a6fdb; }
@media (prefers-color-scheme: dark) { :root { --border: #3d4450; --accent: #5b9cff; } }
* { box-sizing: border-box; }
body {
  font-family: system-ui, -apple-system, "Segoe UI", Roboto, Ubuntu, sans-serif;
  margin: 0; padding: 1.5rem 1rem;
  background: #f4f5f7; color: #1a1d21; line-height: 1.5;
}
@media (prefers-color-scheme: dark) { body { background: #1e2128; color: #e8eaed; } }
main {
  max-width: 24rem; margin: 2rem auto 0;
  background: #fff; border: 1px solid var(--border); border-radius: 10px;
  padding: 1.35rem 1.25rem; text-align: center;
  box-shadow: 0 1px 3px rgba(0,0,0,.06);
}
@media (prefers-color-scheme: dark) { main { background: #282c34; box-shadow: 0 1px 4px rgba(0,0,0,.35); } }
h1 { font-size: 1.15rem; margin: 0 0 .5rem; }
p { margin: 0 0 1rem; font-size: .9rem; opacity: .9; }
a { color: var(--accent); font-weight: 500; text-decoration: none; }
a:hover { text-decoration: underline; }
</style>
</head>
<body><main>
<h1>Settings saved</h1>
<p>MQTT options are stored in flash. You can close this page.</p>
<p><a href="/">← Back to form</a></p>
</main></body></html>"#;
