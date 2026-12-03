#include <iostream>
#include <unistd.h>
#include <sys/wait.h>
#include <vector>
#include <sstream>
#include <cstdlib>
#include <cstdio>
#include <fcntl.h>

using namespace std;

int main() {
    string input;

    while (true) {

        // 1. Display shell prompt
        char cwd[1024];

        if (getcwd(cwd, sizeof(cwd)) == nullptr) {
            perror("getcwd");
            return 1;
        }

        string current = cwd;
        char* home = getenv("HOME");

        if (home != nullptr) {
            string home_dir = home;

            if (current == home_dir ||
                current.find(home_dir + "/") == 0) {
                current.replace(0, home_dir.size(), "~");
            }
        }

        cout << "Enma:" << current << ">";

        if (!getline(cin, input))
            break;

        // 2. Tokenize input
        stringstream ss(input);
        vector<string> tokens;
        string token;

        while (ss >> token) {
            tokens.push_back(token);
        }

        if (tokens.empty())
            continue;

        // 3. Handle built-in commands
        if (tokens[0] == "exit") {
            break;
        }

        if (tokens[0] == "cd") {
            if (tokens.size() < 2) {
                cerr << "cd: missing arguments\n";
            }
            else if (chdir(tokens[1].c_str()) == -1) {
                perror("cd");
            }

            continue;
        }

        if (tokens[0] == "pwd") {
            char pwd[1024];

            if (getcwd(pwd, sizeof(pwd)) == nullptr) {
                perror("pwd");
            }
            else {
                cout << pwd << endl;
            }

            continue;
        }

        if (tokens[0] == "help") {
            cout << "Built-in commands:\n";
            cout << "cd <directory> - Change directory\n";
            cout << "pwd - Print working directory\n";
            cout << "help - Display available commands\n";
            cout << "exit - Exit shell\n";

            continue;
        }

        // 4. Parse output redirection
        bool IO = false;
        bool valid = true;
        bool append = false;
        bool input_redirection=false;
        bool error=false;
        string pathname;

        for (size_t i = 0; i < tokens.size(); i++) {

            if (tokens[i] == ">" || tokens[i] == ">>" || tokens[i]=="<"||tokens[i]=="2>") {

                if (i + 1 >= tokens.size()) {
                    cerr << "syntax error: expected filename after '"
                         << tokens[i] << "'\n";

                    valid = false;
                    break;
                }

                IO = true;
                append = (tokens[i] == ">>");
                input_redirection=(tokens[i]=="<");
                error=(tokens[i]=="2>");
                pathname = tokens[i + 1];

                tokens.erase(tokens.begin() + i,
                             tokens.begin() + i + 2);

                break;
            }
        }

        if (!valid)
            continue;

        if (tokens.empty()) {
            cerr << "syntax error: missing command\n";
            continue;
        }

        // 5. Prepare arguments for execvp()
        vector<char*> args;

        for (auto& str : tokens) {
            args.push_back(&str[0]);
        }

        args.push_back(nullptr);

        // 6. Create child process
        pid_t pid = fork();

        if (pid == 0) {

            // Configure output redirection
            if (IO) {
                int flags;
                int redirect_fd=(input_redirection)?STDIN_FILENO:((error)?STDERR_FILENO:STDOUT_FILENO);
                if (input_redirection) {
              flags = O_RDONLY;
               }
                 else {
                   flags = O_WRONLY | O_CREAT;

                    if (append)
                    flags |= O_APPEND;
                      else
                   flags |= O_TRUNC;
                 }

                int fd = open(pathname.c_str(), flags, 0644);

                if (fd == -1) {
                    perror("open");
                    _exit(1);
                }
                
                if (dup2(fd, redirect_fd) == -1) {
                    perror("dup2");
                    _exit(1);
                }

                if ((fd != redirect_fd) && close(fd) == -1) {
                    perror("close");
                    _exit(1);
                }
            }
            

            // Execute external command
            execvp(args[0], args.data());

            perror("execvp");
            _exit(1);
        }
        else if (pid > 0) {

            // Parent waits for child
            wait(nullptr);
        }
        else {
            perror("fork");
        }
    }

    return 0;
}
