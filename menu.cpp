#include <iostream>
#include <string>
#include <limits>      // 添加这个头文件以使用 numeric_limits
#include <windows.h>   // 添加这个头文件以使用 SetConsoleOutputCP 和 SetConsoleCP
#include "key_generation.h"
#include "encryption_module.h"
#include "decryption_module.h"

using namespace std;

// 声明外部函数（来自main.cpp的FTP客户端）
extern void runFtpClient();

// 显示主菜单
void showMainMenu() {
    cout << "\n========================================" << endl;
    cout << "      FTP Secure Client - Main Menu      " << endl;
    cout << "========================================" << endl;
    cout << "  1. File Transfer (FTP Client)" << endl;
    cout << "  2. Generate RSA Key Pair" << endl;
    cout << "  3. Encrypt File with Public Key" << endl;
    cout << "  4. Decrypt File with Private Key" << endl;
    cout << "  5. Digital Signature" << endl;
    cout << "  0. Exit" << endl;
    cout << "========================================" << endl;
    cout << "Select an option: ";
}

// 更简单的暂停函数
void pause() {
    cout << "\nPress Enter to continue...";
    cin.get();  // 简单等待用户按回车
}

int main() {
    // 设置控制台编码
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    cout << "========================================" << endl;
    cout << "     FTP Secure Client - Version 1.0    " << endl;
    cout << "========================================" << endl;

    int choice = -1;

    while (choice != 0) {
        showMainMenu();

        string input;
        getline(cin, input);

        try {
            choice = stoi(input);
        }
        catch (...) {
            choice = -1;
        }

        switch (choice) {
        case 1:
            cout << "\n=== Starting FTP Client ===" << endl;
            runFtpClient();  // 调用main.cpp中的FTP客户端
            break;

        case 2:
            KeyGeneration::run();  // 调用密钥生成模块
            pause();
            break;

        case 3:
            EncryptionModule::run();  // 调用加密模块
            pause();
            break;

        case 4:
            DecryptionModule::run();  // 调用解密模块
            pause();
            break;

        case 5:
            cout << "\n=== Digital Signature ===" << endl;
            cout << "This feature is coming soon..." << endl;
            pause();
            break;

        case 0:
            cout << "\nExiting program. Goodbye!" << endl;
            break;

        default:
            cout << "\nInvalid option! Please try again." << endl;
            break;
        }
    }

    return 0;
}