# 🐳 BasicContainer — A Docker-like Container Runtime in C

> **B.Tech CSE Operating Systems Project**
> Demonstrates Linux `clone()`, PID/UTS/Mount namespaces, `chroot()`, and a Node.js + Express web terminal dashboard.

---

## ✨ Features

### C Container Runtime (`src/container.c`)
- **Process & Namespace Isolation**: Uses `clone()` with `CLONE_NEWPID`, `CLONE_NEWUTS`, and `CLONE_NEWNS` to isolate PIDs, hostname (`my-container`), and mount points.
- **Filesystem Isolation**: Uses `chroot("./rootfs")` and `chdir("/")` to restrict the container to its own mini root filesystem, and mounts `/proc` inside the container.
- **CLI Support & Validation**: Supports `--help` / `-h`, validates subcommands and arguments with clear error messages, and hints when root (`sudo`) is required.
- **Resource & Exit Handling**: Centralizes stack cleanup, retries `waitpid()` on `EINTR`, reports `128 + signal` when terminated by a signal, and returns standard `127`/`126` codes on `execvp()` failures.

### Web Dashboard & Backend (`server.js`, `index.html`)
- **Interactive Dark Terminal**: Execute commands from the browser with quick-action buttons, execution time display (`elapsed` ms/s), and a one-click **Copy** output button.
- **Smart Input & History**: Navigate command history with `ArrowUp` / `ArrowDown` while preserving unfinished draft input, plus a loading spinner that prevents duplicate submissions.
- **Live Server Status**: Periodically polls `/api/status` every 10 seconds to show real-time connection state.
- **Responsive Layout**: Adapts cleanly to desktop, tablet, and mobile viewports.

---

## 🏗️ Architecture

```text
Browser (index.html)
   │  HTTP (127.0.0.1:3000)
   ▼
Node.js + Express (server.js)
   │  spawn("sudo", ["./container", "run", "/bin/bash", "-c", "<command>"])
   ▼
C Runtime (./container)
   ├── malloc(1 MB child stack)
   ├── clone(CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | SIGCHLD)
   │      ├── sethostname("my-container")
   │      ├── chroot("./rootfs") + chdir("/")
   │      ├── mount("proc", "/proc", "proc", 0, NULL)
   │      └── execvp("/bin/bash", ...)
   └── waitpid() → returns exit code or 128 + signal
```

---

## 🛠️ Installation & Usage

> **Note:** Because this project uses Linux-specific system calls (`clone()`, namespaces, `chroot()`, `mount()`), it **must be run on Linux or WSL2** (Windows Subsystem for Linux). It cannot run natively on Windows.

### 1. Compile the C Container Binary
```bash
make
```
You can test the CLI help output immediately:
```bash
./container --help
```

### 2. Build the Mini Root Filesystem (`./rootfs`)
Copies the required binaries and shared libraries (`ldd`) into `./rootfs` and mounts `/proc`:
```bash
sudo bash setup_rootfs.sh
# or: make setup-rootfs
```

### 3. Install Node.js Dependencies & Start the Server
```bash
npm install
node server.js
```
The server binds to `http://127.0.0.1:3000` by default.

### 4. Open the Dashboard or Use the CLI
- **Web Dashboard**: Open `http://127.0.0.1:3000` (or `http://localhost:3000`) in your browser.
- **Direct CLI**:
  ```bash
  sudo ./container run /bin/bash
  sudo ./container run /bin/ls -la
  ```

---

## ⚙️ Supported Commands

`setup_rootfs.sh` copies 37 standalone binaries plus `bash` built-ins (`cd`, `history`) into `./rootfs`:

- **Navigation & Files**: `pwd`, `ls`, `cd`, `mkdir`, `rmdir`, `touch`, `rm`, `cp`, `mv`, `cat`, `chmod`, `find`
- **Text & Processing**: `echo`, `head`, `tail`, `wc`, `sort`, `uniq`, `grep`, `yes`
- **System & Environment**: `whoami`, `id`, `hostname`, `uname`, `date`, `cal`, `uptime`, `ps`, `df`, `du`, `env`, `printenv`, `which`, `dirname`, `basename`, `sleep`, `clear`, `history`

*(Note: `index.html` lists these in its sidebar; `bash` handles built-ins such as `cd` and `history`.)*

---

## ⚠️ Limitations

- **Linux-only**: Relies on Linux namespaces and `chroot()`.
- **Stateless Web Commands**: Each `/api/run` call spawns a fresh `./container` invocation, so `cd` or environment changes do not persist across separate web commands.
- **No Resource Limits or Network Isolation**: Does not implement `cgroups` (CPU/memory limits), `CLONE_NEWNET` (network namespace), or `CLONE_NEWUSER` (unprivileged user namespaces).
- **10-Second Web Timeout**: Commands run through `/api/run` are terminated after 10 seconds to prevent hanging requests (e.g., `yes`).

---

## 🔒 Security Considerations

- **Educational Project**: Designed for learning OS concepts and college project demonstrations—not for running untrusted workloads in production.
- **Root Privileges**: `./container` requires `sudo` to create namespaces, `chroot()`, and mount `/proc`, and uses `chroot()` rather than `pivot_root()` with capability dropping.
- **Localhost-Only Backend**: `server.js` binds to `127.0.0.1` by default, disables `cors()`, serves only `index.html` at `/` (preventing static access to `server.js`, `src/`, or `.git/`), and validates command length (max 512 chars) and control characters.
