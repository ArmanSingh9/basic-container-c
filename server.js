/**
 * server.js — BasicContainer Web API
 * Node.js + Express backend that bridges the C container binary
 * to the frontend dashboard.
 */

const path = require("path");
const express = require("express");
const { spawn } = require("child_process");

// Minimal comment: this server runs commands inside the container via the web UI

const app = express();
app.disable("x-powered-by");
app.use(express.json({ limit: "16kb" }));

app.use((err, req, res, next) => {
  if (err instanceof SyntaxError && err.status === 400 && "body" in err) {
    return res.status(400).json({ success: false, output: null, error: "Invalid JSON payload." });
  }
  next(err);
});

app.get("/", (req, res) => {
  res.sendFile(path.join(__dirname, "index.html"));
});

// ─── In-memory command history ───────────────────────────────
const commandHistory = [];
const MAX_HISTORY = 100;

// ─── Health check ────────────────────────────────────────────
app.get("/api/status", (req, res) => {
  res.json({
    status: "online",
    uptime: process.uptime(),
    platform: process.platform,
    nodeVersion: process.version,
    historyCount: commandHistory.length,
    timestamp: new Date().toISOString()
  });
});

// ─── Run a command ───────────────────────────────────────────
const MAX_CMD_LENGTH = 512;
const CMD_TIMEOUT_MS = 10000;

app.post("/api/run", (req, res) => {
  const rawCommand = req.body && req.body.command;
  if (typeof rawCommand !== "string") {
    return res.status(400).json({ success: false, output: null, error: "Command must be a string.", command: "" });
  }

  const userInput = rawCommand.trim();
  if (!userInput) {
    return res.status(400).json({ success: false, output: null, error: "Empty command.", command: userInput });
  }

  if (userInput.length > MAX_CMD_LENGTH) {
    return res.status(400).json({
      success: false,
      output: null,
      error: `Command exceeds maximum length of ${MAX_CMD_LENGTH} characters.`,
      command: userInput.slice(0, 64)
    });
  }

  if (/[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]/.test(userInput)) {
    return res.status(400).json({
      success: false,
      output: null,
      error: "Command contains invalid control characters.",
      command: ""
    });
  }

  const startTime = Date.now();

  // We wrap the command in bash -c to support shell built-ins like 'cd' and 'history'
  // and pipes/redirects if the user tries them.
  // Example: sudo ./container run /bin/bash -c "ls -la"
  const spawnArgs = ["./container", "run", "/bin/bash", "-c", userInput];

  const child = spawn("sudo", spawnArgs, { cwd: __dirname });

  let stdout = "";
  let stderr = "";
  let responded = false;
  let timedOut = false;

  const timer = setTimeout(() => {
    timedOut = true;
    child.kill("SIGKILL");
  }, CMD_TIMEOUT_MS);

  child.stdout.on("data", (d) => { stdout += d.toString(); });
  child.stderr.on("data", (d) => { stderr += d.toString(); });

  child.on("close", (code) => {
    clearTimeout(timer);
    if (responded) return;
    responded = true;

    const elapsed = Date.now() - startTime;
    const success = !timedOut && code === 0;
    const cleanOutput = stdout.trim();
    const errorMsg = timedOut
      ? `Command timed out after ${CMD_TIMEOUT_MS / 1000}s.`
      : (stderr.trim() || (success ? null : `Exit code: ${code}`));

    const entry = {
      command: userInput,
      success,
      output: cleanOutput || (errorMsg ? null : "(no output)"),
      error: errorMsg,
      exitCode: code,
      elapsed,
      timestamp: new Date().toISOString()
    };

    commandHistory.unshift(entry);
    if (commandHistory.length > MAX_HISTORY) commandHistory.pop();

    res.json(entry);
  });

  child.on("error", (err) => {
    clearTimeout(timer);
    if (responded) return;
    responded = true;

    const entry = {
      command: userInput,
      success: false,
      output: null,
      error: `Failed to start process: ${err.message}. Make sure './container' binary exists and you are on Linux.`,
      elapsed: Date.now() - startTime,
      timestamp: new Date().toISOString()
    };
    commandHistory.unshift(entry);
    if (commandHistory.length > MAX_HISTORY) commandHistory.pop();
    res.status(500).json(entry);
  });
});

// ─── History ─────────────────────────────────────────────────
app.get("/api/history", (req, res) => {
  res.json({ history: commandHistory });
});

// ─── Clear history ───────────────────────────────────────────
app.delete("/api/history", (req, res) => {
  commandHistory.length = 0;
  res.json({ success: true, message: "History cleared." });
});

// ─── 404 fallback ────────────────────────────────────────────
app.use((req, res) => {
  res.status(404).json({ success: false, error: "Not found." });
});

// ─── Start server ─────────────────────────────────────────────
const PORT = process.env.PORT || 3000;
const HOST = process.env.HOST || "127.0.0.1";
app.listen(PORT, HOST, () => {
  console.log(`\n  ╔══════════════════════════════════════════╗`);
  console.log(`  ║   BasicContainer Web API — Node.js       ║`);
  console.log(`  ╚══════════════════════════════════════════╝`);
  console.log(`\n  🟢 Server running at http://${HOST}:${PORT}`);
  console.log(`  📋 API endpoints:`);
  console.log(`       GET  /api/status`);
  console.log(`       POST /api/run      { command: "ls" }`);
  console.log(`       GET  /api/history`);
  console.log(`       DEL  /api/history\n`);
});
