#include "key_generation.h"
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <ctime>
#include <iomanip>
#include <direct.h>
#include <windows.h>
#include <wincrypt.h>
#include <commdlg.h>  // 添加文件对话框头文件
#include <shlobj.h>   // 添加文件夹选择对话框头文件

#pragma comment(lib, "crypt32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "shell32.lib")

using namespace std;

namespace KeyGeneration {

    // Base64编码
    static string base64Encode(const vector<unsigned char>& data) {
        DWORD neededSize = 0;
        CryptBinaryToStringA(data.data(), data.size(),
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
            NULL, &neededSize);

        vector<char> base64(neededSize);
        CryptBinaryToStringA(data.data(), data.size(),
            CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF,
            base64.data(), &neededSize);

        return string(base64.data());
    }

    // 保存密钥到PEM文件
    static bool saveKeyToFile(const string& filename, const vector<unsigned char>& keyData,
        const string& header, const string& footer) {
        string base64Key = base64Encode(keyData);

        ofstream file(filename);
        if (!file) {
            return false;
        }

        file << header << endl;

        // 每64个字符换行
        for (size_t i = 0; i < base64Key.length(); i += 64) {
            file << base64Key.substr(i, 64) << endl;
        }

        file << footer << endl;
        file.close();

        return true;
    }

    // 获取当前时间戳字符串
    static string getTimestamp() {
        time_t now = time(nullptr);
        tm ltm;

        // 使用安全的localtime_s替代localtime
        localtime_s(&ltm, &now);

        char timestamp[32];
        strftime(timestamp, sizeof(timestamp), "%Y%m%d_%H%M%S", &ltm);
        return string(timestamp);
    }

    // 文件夹选择对话框函数 - 修改返回值来指示用户是否取消
    static bool selectFolderDialog(string& outPath, const string& title) {
        BROWSEINFOA bi = { 0 };
        bi.lpszTitle = title.c_str();
        bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;

        LPITEMIDLIST pidl = SHBrowseForFolderA(&bi);
        if (pidl != 0) {
            char path[MAX_PATH];
            if (SHGetPathFromIDListA(pidl, path)) {
                IMalloc* imalloc = 0;
                if (SUCCEEDED(SHGetMalloc(&imalloc))) {
                    imalloc->Free(pidl);
                    imalloc->Release();
                }
                outPath = string(path);
                return true;  // 用户选择了文件夹
            }
        }
        // pidl == 0 表示用户点击了取消或关闭按钮
        return false;  // 用户取消了操作
    }

    // 生成RSA密钥对
    static bool generateRSAKeyPair(const string& privateKeyPath, const string& publicKeyPath) {
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;
        bool success = false;

        // 获取加密提供者句柄
        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, CRYPT_NEWKEYSET)) {
            // 如果创建新容器失败，尝试打开现有容器
            if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
                cout << "Error: Failed to acquire crypto context" << endl;
                return false;
            }
        }

        // 生成RSA密钥对（2048位）
        if (!CryptGenKey(hProv, CALG_RSA_KEYX, (2048 << 16) | CRYPT_EXPORTABLE, &hKey)) {
            cout << "Error: Failed to generate RSA key pair" << endl;
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 导出公钥
        DWORD pubKeyLen = 0;
        CryptExportKey(hKey, 0, PUBLICKEYBLOB, 0, NULL, &pubKeyLen);

        vector<unsigned char> pubKeyBlob(pubKeyLen);
        if (!CryptExportKey(hKey, 0, PUBLICKEYBLOB, 0, pubKeyBlob.data(), &pubKeyLen)) {
            cout << "Error: Failed to export public key" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 导出私钥
        DWORD privKeyLen = 0;
        CryptExportKey(hKey, 0, PRIVATEKEYBLOB, 0, NULL, &privKeyLen);

        vector<unsigned char> privKeyBlob(privKeyLen);
        if (!CryptExportKey(hKey, 0, PRIVATEKEYBLOB, 0, privKeyBlob.data(), &privKeyLen)) {
            cout << "Error: Failed to export private key" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 保存私钥到文件
        if (!saveKeyToFile(privateKeyPath, privKeyBlob,
            "-----BEGIN RSA PRIVATE KEY-----",
            "-----END RSA PRIVATE KEY-----")) {
            cout << "Error: Failed to save private key" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return false;
        }

        // 保存公钥到文件
        if (!saveKeyToFile(publicKeyPath, pubKeyBlob,
            "-----BEGIN PUBLIC KEY-----",
            "-----END PUBLIC KEY-----")) {
            cout << "Error: Failed to save public key" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return false;
        }

        success = true;

        // 清理
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return success;
    }

    // 显示密钥信息
    static void showKeyInfo(const string& privateKeyPath, const string& publicKeyPath) {
        cout << "\n========================================" << endl;
        cout << "  RSA Key Pair Generated Successfully!  " << endl;
        cout << "========================================" << endl;
        cout << "Key Type: RSA-2048" << endl;
        cout << "Generated at: ";

        time_t now = time(nullptr);
        tm ltm;
        localtime_s(&ltm, &now);
        cout << put_time(&ltm, "%Y-%m-%d %H:%M:%S") << endl;

        // 获取文件大小
        ifstream privFile(privateKeyPath, ios::binary | ios::ate);
        ifstream pubFile(publicKeyPath, ios::binary | ios::ate);

        cout << "\nPrivate Key saved to:" << endl;
        cout << "  " << privateKeyPath << endl;
        cout << "  Size: " << privFile.tellg() << " bytes" << endl;

        cout << "\nPublic Key saved to:" << endl;
        cout << "  " << publicKeyPath << endl;
        cout << "  Size: " << pubFile.tellg() << " bytes" << endl;

        cout << "\nKey Format: PEM (Base64 encoded)" << endl;
        cout << "========================================" << endl;

        privFile.close();
        pubFile.close();
    }

    // 主函数 - 选项2的入口
    void run() {
        cout << "\n=== RSA Key Pair Generation (Option 2) ===" << endl;
        cout << "This will generate a 2048-bit RSA key pair.\n" << endl;

        // 弹出文件夹选择对话框让用户选择保存位置
        cout << "Please select a folder to save the keys..." << endl;

        string saveDir;
        bool userSelected = selectFolderDialog(saveDir, "Select folder to save RSA keys");

        // 检查用户是否取消了选择
        if (!userSelected) {
            cout << "\nFolder selection cancelled. Returning to main menu." << endl;
            cout << "Press any key to continue..." << endl;
            cin.get();  // 等待用户按键
            return;  // 直接返回，不生成密钥
        }

        // 确保路径末尾有反斜杠
        if (saveDir.back() != '\\' && saveDir.back() != '/') {
            saveDir += '\\';
        }

        cout << "\nSelected folder: " << saveDir << endl;

        // 生成带时间戳的文件名
        string timestamp = getTimestamp();
        string privateKeyPath = saveDir + "private_key_" + timestamp + ".pem";
        string publicKeyPath = saveDir + "public_key_" + timestamp + ".pem";

        cout << "\nGenerating RSA key pair..." << endl;
        cout << "This may take a few moments..." << endl;

        // 生成密钥对
        bool success = generateRSAKeyPair(privateKeyPath, publicKeyPath);

        if (success) {
            showKeyInfo(privateKeyPath, publicKeyPath);
        }
        else {
            cout << "\nError: Failed to generate RSA key pair!" << endl;
            cout << "Please check if you have sufficient permissions." << endl;
        }

        cout << "\nPress any key to continue..." << endl;
        cin.get();  // 等待用户按键
    }
}