#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <signal.h>
#include <grp.h>

#define MAX_INPUT 1024
#define MAX_ARGS 512

// Struct to store jobs and its operations
typedef struct job {
    char *name;
    pid_t pid;
    struct job *next;
} job;

void add_job(job **jobs, char *name, int name_size, pid_t pid) {
    job *new_job = malloc(sizeof(job));
    new_job->name = malloc(name_size + 1);
    strncpy(new_job->name, name, name_size);
    new_job->name[name_size] = '\0';
    new_job->pid = pid;
    new_job->next = *jobs;
    *jobs = new_job;
}

void remove_job(job **jobs, pid_t pid) {
    job *current;
    job *previous;
    previous = NULL;
    current = *jobs;
    while (current) {
        if (current->pid == pid) {
            if (previous) {
                previous->next = current->next;
            } else {
                *jobs = current->next;
            }
            free(current->name);
            free(current);
            return;
        }
        previous = current;
        current = current->next;
    }
}

static job *jobs = NULL;


static int initial_stdout = STDOUT_FILENO;

struct group *main_grp; // For background tasks

// Get the status of a job, either RUNNING or FINISHED
char *get_job_status(pid_t pid) {
    int status;
    pid_t result = waitpid(pid, &status, WNOHANG);
    if (result == 0) {
        return "RUNNING";
    } else {
        return "FINISHED";
    }
}

// Prints all the jobs ans their status
void print_job_list(void) {
    job *current;
    printf("All jobs (name, PID, status):\n");
    for (current = jobs; current; current = current->next) {
        printf("%s, %d, %s\n", current->name, current->pid, get_job_status(current->pid));
    }
}

// Brings a process to the foreground
void bring_process_to_foreground(pid_t pid) {
    printf("Bringing process %d to foreground\n", pid);
    // tcsetpgrp(STDIN_FILENO, pid);
    kill(pid, SIGCONT); // Resume the process if it was stopped, import, if not might freeze the shell

    // Wait for the process to terminate or stop
    waitpid(pid, NULL, 0);
    
    // Restore the shell as the foreground process group
    // tcsetpgrp(STDIN_FILENO, getpid());
    // setpgrp();
}

// Parse the input and store the arguments in the args array
void parse_input(char *input, char **args, int *background, char **outfile, int *append, int *pipes_nb, char **infile) {
    char *token;
    int i;
    i = 0;
    *background = 0;
    *outfile = NULL;
    *append = 0;
    *pipes_nb = 0;
    *infile = NULL;
    token = strtok(input, " ");
    while (token != NULL) {
        if (strcmp(token, "&") == 0) {
            *background = 1;
        } else if (strcmp(token, ">") == 0) {
            token = strtok(NULL, " ");
            if (token) *outfile = token;
        } else if (strcmp(token, ">>") == 0) {
            token = strtok(NULL, " ");
            if (token) *outfile = token;
            *append = 1;
        } else if (strcmp(token, "<") == 0) {
            token = strtok(NULL, " ");
            if (token) *infile = token;  // Store input file name
        } else if (strcmp(token, "|") == 0) {
            *pipes_nb += 1;
            args[i++] = token;
        } else {
            args[i++] = token;
        }
        token = strtok(NULL, " ");
    }
    args[i] = NULL;
}

// Print all the arguments in order
void debug_print_args(char **args) {
    int i;
    i = 0;
    while (args[i]) {
        printf("args[%d] = %s\n", i, args[i]);
        i++;
    }
}

// Free all the arguments
void free_args(char **args) {
    int i = 0;
    while (args[i]) {
        free(args[i]);
        i++;
    }
    free(args);
}

void execute_command(char **args, int background, char *outfile, int *append, int *pipes_nb, char *infile) {
    pid_t pid;

    // Built-in commands
    if(strcmp(args[0], "show_jobs") == 0){
        print_job_list();
        return;
    }else if (strcmp(args[0], "fg") == 0) {
        printf("Custom command");
        if (args[1]) {
            pid = atoi(args[1]);
            bring_process_to_foreground(pid);
        } else { printf("Please provide a PID.\n"); }
        return;
    }
    pid = fork();
    if (pid == 0) { // Child process, will execute the command

        if (infile) {
            int fd = open(infile, O_RDONLY);
            if (fd == -1) {
                perror("Error opening input file");
                exit(EXIT_FAILURE);
            }
            dup2(fd, STDIN_FILENO);
            close(fd);
        }

        if (*pipes_nb > 0) { // If there are pipes
            int pipefd[2];
            char **args_second_prg;
            int counter_arg;
            pid_t first_child;
            counter_arg = 0;
            if (pipe(pipefd) == -1) {
                perror("pipe");
                exit(EXIT_FAILURE);
            }

            // Creates the child process that will execute the left part of the pipe
            first_child = fork();
            if (first_child == -1) {
                perror("fork");
                exit(EXIT_FAILURE);
            }

            // Execute the left part of the pipe
            if (first_child == 0) {
                char **args_first_prg;
                int tmp_bl = 0;
                dup2(pipefd[1], STDOUT_FILENO);

                args_first_prg = calloc(MAX_ARGS, sizeof(char *));
                while (args[counter_arg] && strcmp(args[counter_arg], "|") != 0) {
                    args_first_prg[counter_arg] = (char*) strdup(args[counter_arg]); // cc in Minix doesn't like this line, but it works
                    counter_arg++;
                }
                args_first_prg[counter_arg] = NULL;

                execute_command(args_first_prg, 0, NULL, NULL, &tmp_bl, NULL);
                free_args(args_first_prg);
                exit(EXIT_SUCCESS);
            }

            waitpid(first_child, NULL, 0); // Wait for the first child to finish
            dup2(initial_stdout, STDOUT_FILENO); // Reset stdout
            close(pipefd[1]);

            // Redirect stdin to the read end of the pipe.
            // effectivly passing the output on the left side to the input of the right side.
            dup2(pipefd[0], STDIN_FILENO);
            // Parse args for the right side of the pipe
            while (args[counter_arg] && strcmp(args[counter_arg], "|") != 0) {
                counter_arg++;
            }
            args_second_prg = args + 1 + counter_arg;
            close(pipefd[0]);
            (*pipes_nb)--;
            execute_command(args_second_prg, 0, NULL, NULL, pipes_nb, NULL);
            exit(EXIT_SUCCESS);
        }else{ // There are no pipes
            // Checks for redirections and background tasks
            if (outfile && !*append) {
                int fd = open(outfile, O_WRONLY | O_CREAT | O_TRUNC, 0644);
                dup2(fd, STDOUT_FILENO);
                close(fd);
            } else if (outfile && *append) {
                int fd = open(outfile, O_WRONLY | O_CREAT | O_APPEND, 0644);
                dup2(fd, STDOUT_FILENO);
                close(fd);
            }
            if (background) {
                // setpgrp();
                // setgrfile(main_grp); // Minix grp.h function
            }
            execvp(args[0], args);
            perror("exec failed");
            exit(1);
        }
    } else if (pid > 0) {
        add_job(&jobs, args[0], strlen(args[0]), pid);
        if (!background) {
            waitpid(pid, NULL, 0);
        } else {
            printf("Started process %d in background\n", pid);
        }
    } else {
        perror("fork failed");
    }
}

int main(int argc, char *argv[]) {
    char input[MAX_INPUT];
    char *args[MAX_ARGS];
    int background;
    char *outfile;
    int append;
    int pipes_nb;
    job *current;
    char *infile;
    // main_grp = getgrent(); // Minix grp.h function

    printf("Welcome to my shell!\nThe maximum number of arguments is %d\n", MAX_ARGS - 1);

    // Main loop
    while (1) {
        printf("myshell> ");
        if (!fgets(input, MAX_INPUT, stdin)) break;
        input[strcspn(input, "\n")] = 0;
        if (strcmp(input, "exit") == 0) break;
        parse_input(input, args, &background, &outfile, &append, &pipes_nb, &infile);
        if (args[0]) execute_command(args, background, outfile, &append, &pipes_nb, infile);
    }

    // Free all jobs and kills all spawned processes to not leave zombies behind
    for (current = jobs; current; current = current->next) {
        kill(current->pid, SIGKILL);
        free(current->name);
        free(current);
    }
    return 0;
}
