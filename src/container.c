
/*
 * basic-container: A minimal Docker-like container in C
 * Demonstrates: clone(), namespaces, chroot(), process isolation
 *
 * Author: B.Tech CSE OS Project
 * Concepts: PID namespace, UTS namespace, chroot, clone()
 *
 * Compile: gcc -Wall -Wextra -D_GNU_SOURCE -std=c99 -o container src/container.c
 * Run:     sudo ./container run /bin/bash
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sched.h>

/* Minimal comment: this source creates namespaces and runs a command in a new container */
#include <sys/types.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <fcntl.h>
#include <errno.h>
#include <limits.h>

/* ─── Constants ──────────────────────────────────────── */
#define STACK_SIZE  (1024 * 1024)   /* 1 MB stack for child process */
#define ROOTFS_PATH "./rootfs"       /* path to our mini filesystem */
#define CONTAINER_HOSTNAME "my-container"

/* ─── Child process argument bundle ──────────────────── */
typedef struct {
    char **argv;   /* command + args to run inside container */
    int    argc;
} ChildArgs;

/* ─── Forward declarations ───────────────────────────── */
static int  container_main(void *arg);
static int  setup_filesystem(void);
static int  setup_hostname(void);
static void print_banner(void);
static void print_usage(const char *prog, FILE *stream);

/* ═══════════════════════════════════════════════════════
 * main()
 * Parses arguments, allocates stack, and calls clone()
 * ═══════════════════════════════════════════════════════ */
int main(int argc, char *argv[])
{
    // print_banner();

    /* ── Help flag support ── */
    if (argc >= 2 && (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0)) {
        print_usage(argv[0], stdout);
        return EXIT_SUCCESS;
    }

    /* ── Argument validation ── */
    if (argc < 2) {
        fprintf(stderr, "[ERROR] Missing subcommand. Expected 'run' or '--help'.\n\n");
        print_usage(argv[0], stderr);
        return EXIT_FAILURE;
    }

    if (strcmp(argv[1], "run") != 0) {
        fprintf(stderr, "[ERROR] Unknown subcommand '%s'. Expected 'run'.\n\n", argv[1]);
        print_usage(argv[0], stderr);
        return EXIT_FAILURE;
    }

    if (argc < 3 || argv[2][0] == '\0') {
        fprintf(stderr, "[ERROR] Missing command to execute inside the container.\n\n");
        print_usage(argv[0], stderr);
        return EXIT_FAILURE;
    }

    /* ── Build child arg bundle ── */
    ChildArgs child_args;
    child_args.argv = &argv[2];   /* e.g. ["/bin/bash", NULL] */
    child_args.argc = argc - 2;

    int exit_code = EXIT_FAILURE;

    /* ── Allocate stack for child (clone needs its own stack) ── */
    char *child_stack = malloc(STACK_SIZE);
    if (!child_stack) {
        perror("[ERROR] malloc failed for child stack");
        return EXIT_FAILURE;
    }

    /* Stack grows downward on x86; pass the TOP of the buffer */
    char *stack_top = child_stack + STACK_SIZE;

    /*
     * ── clone() — the heart of containers ──
     *
     * Flags used:
     *   CLONE_NEWPID  → new PID namespace  (container sees itself as PID 1)
     *   CLONE_NEWUTS  → new UTS namespace  (container can have its own hostname)
     *   SIGCHLD       → send SIGCHLD to parent when child exits (needed for wait())
     */
    int clone_flags = CLONE_NEWPID | CLONE_NEWUTS | CLONE_NEWNS | SIGCHLD;

    pid_t child_pid = clone(container_main, stack_top, clone_flags, &child_args);
    if (child_pid < 0) {
        perror("[ERROR] clone() failed");
        if (errno == EPERM) {
            fprintf(stderr, "  Hint: Creating Linux namespaces requires root privileges (try 'sudo').\n");
        }
        goto cleanup;
    }

    /* ── Wait for container to finish (retry if interrupted by a signal) ── */
    int status;
    pid_t waited;
    do {
        waited = waitpid(child_pid, &status, 0);
    } while (waited < 0 && errno == EINTR);

    if (waited < 0) {
        perror("[ERROR] waitpid failed");
        goto cleanup;
    }

    if (WIFEXITED(status)) {
        exit_code = WEXITSTATUS(status);
    } else if (WIFSIGNALED(status)) {
        int sig = WTERMSIG(status);
        fprintf(stderr, "[ERROR] Container process terminated by signal %d\n", sig);
        exit_code = 128 + sig;
    }

cleanup:
    free(child_stack);
    child_stack = NULL;
    return exit_code;
}

/* ═══════════════════════════════════════════════════════
 * container_main()
 * This runs INSIDE the new namespaces (in the child process).
 * Steps: setup hostname → chroot → exec command
 * ═══════════════════════════════════════════════════════ */
static int container_main(void *arg)
{
    ChildArgs *ca = (ChildArgs *)arg;

    // printf("[CONTAINER] PID inside container: %d\n", getpid());

    /* Step 1: Set hostname in our isolated UTS namespace */
    if (setup_hostname() != 0) {
        return EXIT_FAILURE;
    }

    /* Step 2: Change root filesystem to our mini rootfs */
    if (setup_filesystem() != 0) {
        return EXIT_FAILURE;
    }

    /* Step 3: Mount proc inside the new mount/pid namespace so ps works */
    if (mount("proc", "/proc", "proc", 0, NULL) != 0) {
        perror("[CONTAINER ERROR] Failed to mount /proc");
        /* Non-fatal, but ps won't work */
    }

    /* Step 4: Set a basic PATH inside the container */
    setenv("PATH", "/bin:/usr/bin:/sbin", 1);
    setenv("HOME", "/root", 1);
    setenv("TERM", "xterm-256color", 1);

    // printf("[CONTAINER] Executing: %s\n", ca->argv[0]);
    // printf("─────────────────────────────────────────\n\n");

    /* Step 5: Replace this process with the requested command */
    execvp(ca->argv[0], ca->argv);

    /* execvp only returns on error */
    int exec_errno = errno;
    fprintf(stderr, "container: %s: %s\n", ca->argv[0], strerror(exec_errno));
    return (exec_errno == ENOENT) ? 127 : 126;
}

/* ═══════════════════════════════════════════════════════
 * setup_filesystem()
 * Uses chroot() to isolate the container to ./rootfs
 * ═══════════════════════════════════════════════════════ */
static int setup_filesystem(void)
{
    /* chroot() changes what "/" means for this process and its children */
    if (chroot(ROOTFS_PATH) != 0) {
        perror("[CONTAINER ERROR] chroot() failed");
        fprintf(stderr, "  Hint: Did you run 'make setup-rootfs' first?\n");
        fprintf(stderr, "  Hint: Are you running as root (sudo)?\n");
        return -1;
    }

    /* After chroot, we must also change our working directory to the new "/" */
    if (chdir("/") != 0) {
        perror("[CONTAINER ERROR] chdir('/') after chroot failed");
        return -1;
    }

    return 0;
}

/* ═══════════════════════════════════════════════════════
 * setup_hostname()
 * Uses sethostname() inside the new UTS namespace.
 * The host's hostname is NOT affected.
 * ═══════════════════════════════════════════════════════ */
static int setup_hostname(void)
{
    if (sethostname(CONTAINER_HOSTNAME, strlen(CONTAINER_HOSTNAME)) != 0) {
        perror("[CONTAINER ERROR] sethostname() failed");
        return -1;
    }
    return 0;
}

/* ═══════════════════════════════════════════════════════
 * Helpers
 * ═══════════════════════════════════════════════════════ */
static void print_banner(void)
{
    printf("\n");
    printf("  ╔══════════════════════════════════════╗\n");
    printf("  ║   Basic Container (Docker-like)      ║\n");
    printf("  ║   OS Project — B.Tech CSE            ║\n");
    printf("  ╚══════════════════════════════════════╝\n");
    printf("\n");
}

static void print_usage(const char *prog, FILE *stream)
{
    fprintf(stream, "BasicContainer — Minimal Docker-like container runtime in C\n\n");
    fprintf(stream, "Usage:\n");
    fprintf(stream, "  sudo %s run <command> [args...]\n", prog);
    fprintf(stream, "  %s --help | -h\n\n", prog);
    fprintf(stream, "Options:\n");
    fprintf(stream, "  -h, --help    Show this help message and exit\n\n");
    fprintf(stream, "Examples:\n");
    fprintf(stream, "  sudo %s run /bin/bash\n", prog);
    fprintf(stream, "  sudo %s run /bin/ls -la\n", prog);
    fprintf(stream, "  sudo %s run /bin/echo Hello World\n", prog);
}
// change 1
// new feature
