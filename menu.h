#ifndef MENU_H
#define MENU_H

#include <string>

// 菜单类
class Menu {
public:
    // 显示主菜单
    static void showMainMenu();

    // 运行FTP客户端
    static void runFtpClient();

    // 运行密钥生成
    static void runKeyGeneration();

    // 运行文件加密
    static void runFileEncryption();

    // 运行文件解密
    static void runFileDecryption();

    // 运行数字签名
    static void runDigitalSignature();

    // 获取用户输入
    static std::string getUserInput(const std::string& prompt);

    // 获取整数输入
    static int getIntInput(const std::string& prompt);

    // 暂停并等待用户按键
    static void pause();
};

#endif
