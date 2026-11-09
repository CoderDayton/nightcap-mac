// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Thin Mach-O callers of posix_spawn; the host test checks the results.

typedef void* posix_spawnattr_t;
typedef void* posix_spawn_file_actions_t;
typedef unsigned sigset_t;
typedef int pid_t;

int posix_spawn(pid_t*, const char*, const posix_spawn_file_actions_t*, const posix_spawnattr_t*, char* const[],
                char* const[]);
int posix_spawnp(pid_t*, const char*, const posix_spawn_file_actions_t*, const posix_spawnattr_t*, char* const[],
                 char* const[]);
int posix_spawnattr_init(posix_spawnattr_t*);
int posix_spawnattr_destroy(posix_spawnattr_t*);
int posix_spawnattr_setflags(posix_spawnattr_t*, short);
int posix_spawnattr_setsigdefault(posix_spawnattr_t*, const sigset_t*);
int posix_spawnattr_setsigmask(posix_spawnattr_t*, const sigset_t*);
int posix_spawn_file_actions_init(posix_spawn_file_actions_t*);
int posix_spawn_file_actions_destroy(posix_spawn_file_actions_t*);
int posix_spawn_file_actions_addclose(posix_spawn_file_actions_t*, int);
int posix_spawn_file_actions_adddup2(posix_spawn_file_actions_t*, int, int);
int posix_spawn_file_actions_addinherit_np(posix_spawn_file_actions_t*, int);
int posix_spawn_file_actions_addopen(posix_spawn_file_actions_t*, int, const char*, int, unsigned short);

int probe_spawn(pid_t* pid, const char* path, const posix_spawn_file_actions_t* actions,
                const posix_spawnattr_t* attr, char* const argv[], char* const envp[]) {
  return posix_spawn(pid, path, actions, attr, argv, envp);
}

int probe_spawnp(pid_t* pid, const char* file, const posix_spawn_file_actions_t* actions,
                 const posix_spawnattr_t* attr, char* const argv[], char* const envp[]) {
  return posix_spawnp(pid, file, actions, attr, argv, envp);
}

int probe_attr_init(posix_spawnattr_t* a) { return posix_spawnattr_init(a); }
int probe_attr_destroy(posix_spawnattr_t* a) { return posix_spawnattr_destroy(a); }
int probe_attr_setflags(posix_spawnattr_t* a, short flags) { return posix_spawnattr_setflags(a, flags); }
int probe_attr_setsigdefault(posix_spawnattr_t* a, sigset_t set) { return posix_spawnattr_setsigdefault(a, &set); }
int probe_attr_setsigmask(posix_spawnattr_t* a, sigset_t set) { return posix_spawnattr_setsigmask(a, &set); }

int probe_actions_init(posix_spawn_file_actions_t* f) { return posix_spawn_file_actions_init(f); }
int probe_actions_destroy(posix_spawn_file_actions_t* f) { return posix_spawn_file_actions_destroy(f); }
int probe_addclose(posix_spawn_file_actions_t* f, int fd) { return posix_spawn_file_actions_addclose(f, fd); }
int probe_adddup2(posix_spawn_file_actions_t* f, int fd, int to) { return posix_spawn_file_actions_adddup2(f, fd, to); }
int probe_addinherit(posix_spawn_file_actions_t* f, int fd) { return posix_spawn_file_actions_addinherit_np(f, fd); }
int probe_addopen(posix_spawn_file_actions_t* f, int fd, const char* path, int flags, unsigned short mode) {
  return posix_spawn_file_actions_addopen(f, fd, path, flags, mode);
}

int main(void) { return 0; }
