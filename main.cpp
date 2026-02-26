#define _CRT_SECURE_NO_WARNINGS
#include "FTPClient.h"
#include <iostream>
#include <conio.h>
#include <string>
#include <sstream>

using namespace std;

void PrintMenu(CFTPClient& client) {
    cout << "\n=== FTP Client Menu ===\n";

    if (!client.IsLoggedIn()) {
        cout << "1. Connect to server\n";
        cout << "2. Register new account\n";
        cout << "3. Login\n";
    }
    else {
        cout << "Current user: " << client.GetUsername() << "\n";
        cout << "Session token: " << client.GetSessionToken() << "\n";
        cout << "4. List directory\n";
        cout << "5. Change directory\n";
        cout << "6. Download file\n";
        cout << "7. Upload file\n";
        cout << "8. Delete file\n";
        cout << "9. Rename file\n";
        cout << "10. Who am I (user info)\n";
        cout << "11. List online users\n";
        cout << "12. Set transfer mode\n";
        cout << "13. Set connection mode\n";
        cout << "14. Show current directory\n";
        cout << "15. Logout\n";
    }

    cout << "0. Exit\n";
    cout << "Choice: ";
}

string GetHiddenInput() {
    string password;
    char ch;

    while ((ch = _getch()) != '\r') {
        if (ch == '\b') {
            if (!password.empty()) {
                password.pop_back();
                cout << "\b \b";
            }
        }
        else {
            password += ch;
            cout << '*';
        }
    }
    cout << endl;

    return password;
}

int main() {
    CFTPClient client;
    string input;
    int choice;
    BOOL running = TRUE;

    cout << "=== FTP Client with User Management ===\n";
    cout << "Version 2.0 - Supports registration and session management\n\n";

    while (running) {
        PrintMenu(client);
        getline(cin, input);
        choice = atoi(input.c_str());

        if (!client.IsLoggedIn()) {
            // 未登录状态菜单
            switch (choice) {
            case 1: { // Connect
                if (client.GetState() >= STATE_CONNECTED) {
                    cout << "Already connected to server\n";
                    break;
                }

                string server;
                int port;

                cout << "Enter server address: ";
                getline(cin, server);
                cout << "Enter port (default 21): ";
                getline(cin, input);
                port = input.empty() ? 21 : atoi(input.c_str());

                if (client.Connect(server.c_str(), port)) {
                    cout << "Connected to server\n";

                    // 如果已保存会话，提示自动登录
                    if (client.GetSessionToken() && strlen(client.GetSessionToken()) > 0) {
                        cout << "Saved session found. Use option 3 to login.\n";
                    }
                }
                else {
                    cout << "Connection failed\n";
                }
                break;
            }

            case 2: { // Register
                if (client.GetState() < STATE_CONNECTED) {
                    cout << "Please connect to server first\n";
                    break;
                }

                string username, password, confirmPassword, email;

                cout << "Username (min 3 characters): ";
                getline(cin, username);

                // 去除可能的空格
                username.erase(0, username.find_first_not_of(" \t"));
                username.erase(username.find_last_not_of(" \t") + 1);

                if (username.length() < 3) {
                    cout << "Username too short (minimum 3 characters)\n";
                    break;
                }

                cout << "Password (min 6 characters): ";
                password = GetHiddenInput();

                // 去除密码中的空格（密码不应该有空格）
                password.erase(remove_if(password.begin(), password.end(), ::isspace), password.end());

                if (password.length() < 6) {
                    cout << "Password too short (minimum 6 characters)\n";
                    break;
                }

                cout << "Confirm password: ";
                confirmPassword = GetHiddenInput();
                confirmPassword.erase(remove_if(confirmPassword.begin(), confirmPassword.end(), ::isspace), confirmPassword.end());

                if (password != confirmPassword) {
                    cout << "Passwords do not match\n";
                    break;
                }

                cout << "Email (optional, press Enter to skip): ";
                getline(cin, email);

                // 去除邮箱首尾空格
                email.erase(0, email.find_first_not_of(" \t"));
                email.erase(email.find_last_not_of(" \t") + 1);

                // 显示将要发送的信息
                cout << "\nSending registration request...\n";
                cout << "Username: [" << username << "]\n";
                cout << "Password: [" << string(password.length(), '*') << "]\n";
                if (!email.empty()) {
                    cout << "Email: [" << email << "]\n";
                }

                // 调用注册函数
                if (client.Register(username.c_str(), password.c_str(),
                    email.empty() ? NULL : email.c_str())) {
                    cout << "\nRegistration successful! Please login.\n";
                }
                else {
                    cout << "\nRegistration failed. Please try again.\n";
                }
                break;
            }

            case 3: { // Login
                if (client.GetState() < STATE_CONNECTED) {
                    cout << "Please connect to server first\n";
                    break;
                }

                string username, password;
                int retryCount = 0;
                BOOL loggedIn = FALSE;

                while (!loggedIn && retryCount < 3) {
                    cout << "Username: ";
                    getline(cin, username);

                    cout << "Password: ";
                    password = GetHiddenInput();

                    if (client.Login(username.c_str(), password.c_str())) {
                        loggedIn = TRUE;
                        cout << "Login successful! Welcome " << username << "\n";
                    }
                    else {
                        retryCount++;
                        if (retryCount < 3) {
                            cout << "Login failed. " << (3 - retryCount) << " attempts remaining.\n";
                        }
                    }
                }

                if (!loggedIn) {
                    cout << "Login failed after 3 attempts.\n";
                }
                break;
            }

            case 0: // Exit
                running = FALSE;
                client.Disconnect();
                cout << "Goodbye!\n";
                break;

            default:
                cout << "Invalid choice\n";
                break;
            }
        }
        else {
            // 已登录状态菜单
            switch (choice) {
            case 4: { // List directory
                string path;
                cout << "Enter path (or press Enter for current dir): ";
                getline(cin, path);

                if (path.empty()) {
                    client.ListDirectory(NULL);
                }
                else {
                    client.ListDirectory(path.c_str());
                }
                break;
            }

            case 5: { // Change directory
                string path;
                cout << "Enter directory path: ";
                getline(cin, path);

                if (client.ChangeDirectory(path.c_str())) {
                    char currentDir[MAX_PATH];
                    client.GetCurrentDirectory(currentDir, sizeof(currentDir));
                    cout << "Current directory: " << currentDir << endl;
                }
                break;
            }

            case 6: { // Download file
                string remoteFile, localFile;

                cout << "Enter remote filename: ";
                getline(cin, remoteFile);
                cout << "Enter local filename (or press Enter for same name): ";
                getline(cin, localFile);

                if (localFile.empty()) {
                    localFile = remoteFile;
                }

                if (client.DownloadFile(remoteFile.c_str(), localFile.c_str())) {
                    cout << "File downloaded successfully\n";
                }
                else {
                    cout << "Download failed\n";
                }
                break;
            }

            case 7: { // Upload file
                string localFile, remoteFile;

                cout << "Enter local filename: ";
                getline(cin, localFile);
                cout << "Enter remote filename (or press Enter for same name): ";
                getline(cin, remoteFile);

                if (remoteFile.empty()) {
                    remoteFile = localFile;
                }

                if (client.UploadFile(localFile.c_str(), remoteFile.c_str())) {
                    cout << "File uploaded successfully\n";
                }
                else {
                    cout << "Upload failed\n";
                }
                break;
            }

            case 8: { // Delete file
                string filename;
                cout << "Enter filename to delete: ";
                getline(cin, filename);

                cout << "Are you sure? (y/n): ";
                getline(cin, input);

                if (input == "y" || input == "Y") {
                    if (client.DeleteFile(filename.c_str())) {
                        cout << "File deleted successfully\n";
                    }
                    else {
                        cout << "Delete failed\n";
                    }
                }
                break;
            }

            case 9: { // Rename file
                string oldName, newName;

                cout << "Enter old filename: ";
                getline(cin, oldName);
                cout << "Enter new filename: ";
                getline(cin, newName);

                if (client.RenameFile(oldName.c_str(), newName.c_str())) {
                    cout << "File renamed successfully\n";
                }
                else {
                    cout << "Rename failed\n";
                }
                break;
            }

            case 10: { // Who am I
                client.WhoAmI();
                break;
            }

            case 11: { // List online users
                client.ListOnlineUsers();
                break;
            }

            case 12: { // Set transfer mode
                cout << "Select mode:\n";
                cout << "1. Binary\n";
                cout << "2. ASCII\n";
                cout << "Choice: ";
                getline(cin, input);

                int mode = atoi(input.c_str());
                if (mode == 1) {
                    client.SetTransferMode(TRANSFER_BINARY);
                    cout << "Transfer mode set to BINARY\n";
                }
                else if (mode == 2) {
                    client.SetTransferMode(TRANSFER_ASCII);
                    cout << "Transfer mode set to ASCII\n";
                }
                break;
            }

            case 13: { // Set connection mode
                cout << "Select mode:\n";
                cout << "1. Passive (recommended)\n";
                cout << "2. Active\n";
                cout << "Choice: ";
                getline(cin, input);

                int mode = atoi(input.c_str());
                client.SetPassiveMode(mode == 1);
                cout << (mode == 1 ? "Passive mode enabled\n" : "Active mode enabled\n");
                break;
            }

            case 14: { // Show current directory
                char currentDir[MAX_PATH];
                if (client.GetCurrentDirectory(currentDir, sizeof(currentDir))) {
                    cout << "Current directory: " << currentDir << endl;
                }
                break;
            }

            case 15: { // Logout
                if (client.Logout()) {
                    cout << "Logged out successfully\n";
                }
                break;
            }

            case 0: // Exit
                running = FALSE;
                client.Disconnect();
                cout << "Goodbye!\n";
                break;

            default:
                cout << "Invalid choice\n";
                break;
            }
        }
    }

    return 0;
}