# MyGit - Minimalist Version Control System (v1.0)

[![CI](https://img.shields.io/github/actions/workflow/status/Abolfazlrwm/My-Git/ci.yml?branch=main&label=CI&labelColor=1a1b26)](https://github.com/Abolfazlrwm/My-Git/actions) [![C++17](https://img.shields.io/badge/C%2B%2B-17-00599C?style=flat&logo=cplusplus&labelColor=1a1b26)](https://en.cppreference.com) [![License: MIT](https://img.shields.io/badge/License-MIT-3fb950?style=flat&labelColor=1a1b26)](LICENSE)

MyGit is a lightweight, terminal-based version control system implemented in **Modern C++**. This project demonstrates clean architecture, SOLID principles, and low-level file manipulation without relying on external libraries.

<p align="center"><img src="assets/terminal-demo.png" alt="mygit terminal demo" width="88%"></p>



## 🚀 Overview
MyGit mimics the core functionality of Git, allowing you to initialize repositories, track file changes, and navigate through history. It uses a **content-addressable storage** model, where files are identified by their unique hashes.

## ✨ Features (v1.0)
- **Repository Initialization**: Set up the necessary internal structure (`.mygit`).
- **Staging Area**: Snapshot files and track them before committing.
- **Content-Addressable Storage**: Files are stored as objects based on their content hash.
- **Commit History**: Create immutable snapshots of your project with timestamps and messages.
- **Log System**: Traverse and view the history of your project.
- **Checkout**: Restore your working directory to any previous commit state.

## 🏗 Architecture
The project follows a **Layered Architecture**:
1.  **CLI Layer**: Handles user input and command parsing (`main.cpp`).
2.  **Logic Layer**: Manages the orchestration of versioning operations (`MyGit.cpp`).
3.  **Storage Layer**: Handles direct I/O operations and directory management.

## 🛠 Installation & Build
Since this version is designed for maximum compatibility, it doesn't require CMake. You can compile it directly using `g++`.

### Prerequisites
- GCC/G++ Compiler (Supporting C++11 or higher)

### Build Command
Run the following command in the root directory:
```bash
g++ src/*.cpp -I include -o mygit