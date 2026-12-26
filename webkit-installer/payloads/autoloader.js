// Vice Machine (VMCH00001) — Unified Cold/Warm Boot Orchestrator
// Based on PS5 LiteJB autoloader (MIT), extended by @ThePajaXD with
// interactive Warm-Boot Guard callbacks (ACTION:LEONIDA / ACTION:LAUNCH_GAME)
// so warm sessions never re-inject kstuff/OnionHEN while keeping on-demand
// Leonida and GTA VI launch working whether elfldr (:9021) is open or closed.

const NR = {
  SOCKET: 0x61,
  CONNECT: 0x62,
  CLOSE: 6,
  GETUID: 24,
};

function failed(val) {
  return (val.low | 0) === -1;
}

async function isLoopbackPortOpen(api, port) {
  let fd = -1;
  try {
    const addr = api.p.malloc(16, 1);
    for (let i = 0; i < 16; i++) api.p.write1(addr.add32(i), 0);
    // sockaddr_in: len 16, AF_INET (2), port (big-endian), 127.0.0.1
    const hi = (port >> 8) & 0xff;
    const lo = port & 0xff;
    [16, 2, hi, lo, 127, 0, 0, 1].forEach((v, i) => api.p.write1(addr.add32(i), v));

    const sock = await api.chain.syscall(NR.SOCKET, 2, 1, 0);
    if (failed(sock)) return false;
    fd = sock.low | 0;

    const connected = await api.chain.syscall(NR.CONNECT, fd, addr, 16);
    return (connected.low | 0) === 0;
  } catch {
    return false;
  } finally {
    if (fd >= 0) {
      try { await api.chain.syscall(NR.CLOSE, fd); } catch {}
    }
  }
}

async function isJailbroken(api) {
  try {
    const uid = await api.chain.syscall(NR.GETUID);
    return (uid.low | 0) === 0;
  } catch {
    return false;
  }
}

function selectExploit() {
  return {
    file: "payloads/relapse.js",
    fallback: "relapse.js",
    args: [],
    reason: "Wobkot Relapse",
  };
}

async function fetchText(primary, fallback) {
  try {
    const res = await fetch(primary);
    if (res.ok) return await res.text();
  } catch (e) {}
  if (fallback) {
    const res2 = await fetch(fallback);
    if (res2.ok) return await res2.text();
  }
  throw new Error("Could not load " + primary);
}

async function dispatchWarmAction(api, elfName, slotAction, needExploit) {
  const autoloadCode = await fetchText("payloads/autoload.js", "autoload.js");
  const url = elfName + "?slot=" + encodeURIComponent(slotAction);
  await api.log(`[*] Warm-boot action: pre-fetching ${elfName} (${slotAction})...`, "info");

  const elfResp = await fetch(url);
  if (!elfResp.ok) throw new Error("Failed to fetch " + url);
  const elfBytes = await elfResp.arrayBuffer();

  if (needExploit) {
    const choice = selectExploit();
    const exploitCode = await fetchText(choice.file, choice.fallback);
    await api.log(`[*] Starting elfldr (:9021) for ${slotAction}...`, "info");
    const exploitResult = await api.executePayload(exploitCode, choice.args || []);
    if (exploitResult && exploitResult.failed) {
      throw new Error(choice.file + " failed while starting elfldr for " + slotAction);
    }
  }

  await api.log(`[*] Sending ${slotAction} via ${elfName}...`, "info");
  await api.executePayload(autoloadCode, [elfName, elfBytes]);
}

return async function (api) {
  await api.log("[*] Vice Machine orchestrator initialized (Wobkot engine)", "info");

  const elfName = (api && Array.isArray(api.args) && api.args[0]) || "vice-runner.elf";
  const elfldrActive = await isLoopbackPortOpen(api, 9021);
  const ftpActive = !elfldrActive && (await isLoopbackPortOpen(api, 2121));
  const jb = !elfldrActive && !ftpActive && (await isJailbroken(api));

  if (elfldrActive || ftpActive || jb) {
    const reason = elfldrActive
      ? "elfldr activo en 127.0.0.1:9021"
      : ftpActive
        ? "ftpsrv activo en 127.0.0.1:2121 (sesión ya jailbreakeada)"
        : "proceso ya jailbreakeado (uid 0)";
    await api.log(`[+] Warm session detected (${reason}). Blocking kstuff/OnionHEN.`, "success");

    const ui = typeof window !== "undefined" ? window.ViceMachineUI : null;
    if (ui && typeof ui.enterWarmBootGuard === "function") {
      const needExploit = !elfldrActive;
      await new Promise((resolve) => {
        let busy = false;
        const runAction = async (slotAction) => {
          if (busy) return;
          busy = true;
          try {
            await dispatchWarmAction(api, elfName, slotAction, needExploit);
            resolve();
          } catch (err) {
            busy = false;
            await api.log(`[-] ${slotAction} failed: ${err && err.message ? err.message : err}`, "error");
            throw err;
          }
        };

        ui.enterWarmBootGuard({
          canLeonida: true,
          telemetry: `Detectado: ${reason} · kstuff/OnionHEN bloqueados`,
          onLeonida: () => runAction("ACTION:LEONIDA"),
          onLaunchGame: () => runAction("ACTION:LAUNCH_GAME"),
          onReturnMenu: () => {},
        });
      });
    }
    return;
  }

  await api.log("[*] Cold boot detected (ports 9021 & 2121 closed).", "info");

  // Wait for profile selection BEFORE fetching relapse.js/autoload.js to keep
  // WebKit heap pressure minimal during UI countdown & profile selection.
  const ui = typeof window !== "undefined" ? window.ViceMachineUI : null;
  if (ui && typeof ui.waitForProfileSelection === "function") {
    await ui.waitForProfileSelection();
  }

  const choice = selectExploit();
  await api.log(`[*] Auto-dispatch: selected ${choice.file} (${choice.reason})`, "info");

  const exploitCode = await fetchText(choice.file, choice.fallback);
  const autoloadCode = await fetchText("payloads/autoload.js", "autoload.js");

  await api.log(`[*] Pre-fetching ${elfName}...`, "info");
  let elfBytes = null;
  try {
    const elfResp = await fetch(elfName);
    if (elfResp.ok) {
      elfBytes = await elfResp.arrayBuffer();
    }
  } catch (e) {}

  const exploitResult = await api.executePayload(exploitCode, choice.args || []);
  if (exploitResult && exploitResult.failed) {
    throw new Error(choice.file + " failed; refusing to send the ELF payload");
  }

  await api.log(`[*] Staging and sending ${elfName}...`, "info");
  await api.executePayload(autoloadCode, [elfName, elfBytes]);
};
