#include "encryption_module.h"
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <windows.h>
#include <wincrypt.h>
#include <commdlg.h>
#include <algorithm>

#pragma comment(lib, "crypt32.lib")

using namespace std;

namespace EncryptionModule {

    // 加密包结构
    struct EncryptedPackage {
        vector<unsigned char> encryptedAesKey;  // RSA加密的AES密钥
        vector<unsigned char> encryptedData;     // AES加密的文件数据
        vector<unsigned char> iv;                 // 初始化向量
        size_t originalSize;                      // 原始文件大小
    };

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

    // Base64解码
    static vector<unsigned char> base64Decode(const string& base64) {
        DWORD neededSize = 0;
        CryptStringToBinaryA(base64.c_str(), base64.length(),
            CRYPT_STRING_BASE64, NULL, &neededSize,
            NULL, NULL);

        vector<unsigned char> data(neededSize);
        CryptStringToBinaryA(base64.c_str(), base64.length(),
            CRYPT_STRING_BASE64, data.data(), &neededSize,
            NULL, NULL);

        return data;
    }

    // 从PEM文件加载密钥
    static vector<unsigned char> loadKeyFromFile(const string& filename) {
        ifstream file(filename);
        if (!file) {
            return vector<unsigned char>();
        }

        string line;
        string base64Key;
        bool inKey = false;

        while (getline(file, line)) {
            if (line.find("-----BEGIN") != string::npos) {
                inKey = true;
                continue;
            }
            if (line.find("-----END") != string::npos) {
                break;
            }
            if (inKey && !line.empty()) {
                base64Key += line;
            }
        }

        file.close();

        if (base64Key.empty()) {
            return vector<unsigned char>();
        }

        return base64Decode(base64Key);
    }

    // 生成随机AES密钥（256位）
    static vector<unsigned char> generateAESKey() {
        vector<unsigned char> key(32); // 256位 = 32字节
        HCRYPTPROV hProv = 0;

        if (CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            CryptGenRandom(hProv, key.size(), key.data());
            CryptReleaseContext(hProv, 0);
        }

        return key;
    }

    // 生成随机IV（128位）
    static vector<unsigned char> generateIV() {
        vector<unsigned char> iv(16); // 128位 = 16字节
        HCRYPTPROV hProv = 0;

        if (CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            CryptGenRandom(hProv, iv.size(), iv.data());
            CryptReleaseContext(hProv, 0);
        }

        return iv;
    }

    // RSA公钥加密
    static vector<unsigned char> rsaEncrypt(const vector<unsigned char>& publicKeyBlob,
        const vector<unsigned char>& data) {
        vector<unsigned char> encryptedData;
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;

        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            return encryptedData;
        }

        // 导入公钥
        if (!CryptImportKey(hProv, publicKeyBlob.data(), publicKeyBlob.size(),
            0, 0, &hKey)) {
            CryptReleaseContext(hProv, 0);
            return encryptedData;
        }

        // 获取加密后的数据大小
        DWORD dataSize = data.size();
        DWORD encryptedSize = dataSize;
        vector<unsigned char> tempData = data;

        if (!CryptEncrypt(hKey, 0, TRUE, 0, NULL, &encryptedSize, dataSize)) {
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return encryptedData;
        }

        // 执行加密
        encryptedData.resize(encryptedSize);
        copy(data.begin(), data.end(), encryptedData.begin());
        DWORD encryptedDataSize = dataSize;

        if (!CryptEncrypt(hKey, 0, TRUE, 0, encryptedData.data(),
            &encryptedDataSize, encryptedSize)) {
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return vector<unsigned char>();
        }

        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return encryptedData;
    }

    // AES加密
    static vector<unsigned char> aesEncrypt(const vector<unsigned char>& key,
        const vector<unsigned char>& data,
        vector<unsigned char>& iv) {
        vector<unsigned char> encryptedData;
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;

        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            return encryptedData;
        }

        // 创建AES密钥
        struct {
            BLOBHEADER header;
            DWORD keyLength;
            BYTE keyBytes[32];
        } aesKeyBlob;

        aesKeyBlob.header.bType = PLAINTEXTKEYBLOB;
        aesKeyBlob.header.bVersion = CUR_BLOB_VERSION;
        aesKeyBlob.header.reserved = 0;
        aesKeyBlob.header.aiKeyAlg = CALG_AES_256;
        aesKeyBlob.keyLength = 32;
        memcpy(aesKeyBlob.keyBytes, key.data(), 32);

        if (!CryptImportKey(hProv, (BYTE*)&aesKeyBlob, sizeof(aesKeyBlob),
            0, 0, &hKey)) {
            CryptReleaseContext(hProv, 0);
            return encryptedData;
        }

        // 设置IV
        if (!CryptSetKeyParam(hKey, KP_IV, iv.data(), 0)) {
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return encryptedData;
        }

        // 准备加密数据
        DWORD dataSize = data.size();
        DWORD encryptedSize = dataSize + 16; // AES块大小
        encryptedData.resize(encryptedSize);
        copy(data.begin(), data.end(), encryptedData.begin());

        if (!CryptEncrypt(hKey, 0, TRUE, 0, encryptedData.data(),
            &dataSize, encryptedSize)) {
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return vector<unsigned char>();
        }

        encryptedData.resize(dataSize);
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return encryptedData;
    }

    // 保存加密包到文件
    static bool saveEncryptedPackage(const string& filename, const EncryptedPackage& package) {
        ofstream file(filename, ios::binary);
        if (!file) {
            cout << "Error: Cannot create output file!" << endl;
            return false;
        }

        try {
            // 写入IV大小和IV
            size_t ivSize = package.iv.size();
            file.write(reinterpret_cast<const char*>(&ivSize), sizeof(ivSize));
            file.write(reinterpret_cast<const char*>(package.iv.data()), ivSize);

            // 写入加密的AES密钥大小和密钥
            size_t keySize = package.encryptedAesKey.size();
            file.write(reinterpret_cast<const char*>(&keySize), sizeof(keySize));
            file.write(reinterpret_cast<const char*>(package.encryptedAesKey.data()), keySize);

            // 写入原始文件大小
            file.write(reinterpret_cast<const char*>(&package.originalSize), sizeof(package.originalSize));

            // 写入加密的文件数据大小和数据
            size_t dataSize = package.encryptedData.size();
            file.write(reinterpret_cast<const char*>(&dataSize), sizeof(dataSize));
            file.write(reinterpret_cast<const char*>(package.encryptedData.data()), dataSize);

            file.close();

            // 验证文件是否成功创建
            ifstream checkFile(filename);
            if (checkFile) {
                checkFile.close();
                return true;
            }
        }
        catch (const exception& e) {
            cout << "Error during file save: " << e.what() << endl;
            file.close();
            return false;
        }

        return false;
    }

    // 选择文件对话框
    static string selectFileDialog(const string& title, const string& filter) {
        OPENFILENAMEA ofn;
        char fileName[MAX_PATH] = "";

        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;
        ofn.lpstrFilter = filter.c_str();
        ofn.lpstrFile = fileName;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = title.c_str();
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY;

        if (GetOpenFileNameA(&ofn)) {
            return string(fileName);
        }
        return "";
    }

    // 保存文件对话框
    static string saveFileDialog(const string& title, const string& filter, const string& defaultExt) {
        OPENFILENAMEA ofn;
        char fileName[MAX_PATH] = "";

        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;
        ofn.lpstrFilter = filter.c_str();
        ofn.lpstrFile = fileName;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = title.c_str();
        ofn.lpstrDefExt = defaultExt.c_str();
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;

        if (GetSaveFileNameA(&ofn)) {
            return string(fileName);
        }
        return "";
    }

    // 主函数 - 选项3的入口
    void run() {
        cout << "\n=== File Encryption (Option 3) ===" << endl;
        cout << "This will encrypt a file using AES-256, then encrypt the AES key with RSA public key.\n" << endl;

        // 选择公钥文件
        cout << "Please select the public key file (PEM format)..." << endl;
        string publicKeyPath = selectFileDialog("Select Public Key File", "PEM Files\0*.pem\0All Files\0*.*\0");

        if (publicKeyPath.empty()) {
            cout << "No public key file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected public key: " << publicKeyPath << endl;

        // 加载公钥
        vector<unsigned char> publicKeyBlob = loadKeyFromFile(publicKeyPath);
        if (publicKeyBlob.empty()) {
            cout << "Error: Failed to load public key!" << endl;
            return;
        }

        // 选择要加密的文件
        cout << "\nPlease select the file to encrypt..." << endl;
        string inputFilePath = selectFileDialog("Select File to Encrypt", "All Files\0*.*\0");

        if (inputFilePath.empty()) {
            cout << "No file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected file: " << inputFilePath << endl;

        // 生成默认输出文件名
        string defaultOutput = inputFilePath + ".encrypted";
        cout << "\nDefault output file: " << defaultOutput << endl;

        // 选择输出文件位置
        cout << "Please select where to save the encrypted package..." << endl;
        string outputFilePath = saveFileDialog("Save Encrypted Package As",
            "Encrypted Files\0*.encrypted\0All Files\0*.*\0",
            "encrypted");

        if (outputFilePath.empty()) {
            outputFilePath = defaultOutput;
            cout << "Using default path: " << outputFilePath << endl;
        }

        // 确保输出文件有正确的扩展名
        if (outputFilePath.find(".encrypted") == string::npos) {
            outputFilePath += ".encrypted";
        }

        // 读取要加密的文件
        ifstream inputFile(inputFilePath, ios::binary | ios::ate);
        if (!inputFile) {
            cout << "Error: Cannot open input file!" << endl;
            return;
        }

        streampos fileSize = inputFile.tellg();
        inputFile.seekg(0, ios::beg);

        vector<unsigned char> fileData(fileSize);
        inputFile.read(reinterpret_cast<char*>(fileData.data()), fileSize);
        inputFile.close();

        cout << "\nFile loaded. Size: " << fileSize << " bytes" << endl;

        // 生成AES密钥和IV
        cout << "Generating AES-256 key and IV..." << endl;
        vector<unsigned char> aesKey = generateAESKey();
        vector<unsigned char> iv = generateIV();

        // 使用公钥加密AES密钥
        cout << "Encrypting AES key with RSA public key..." << endl;
        vector<unsigned char> encryptedAesKey = rsaEncrypt(publicKeyBlob, aesKey);
        if (encryptedAesKey.empty()) {
            cout << "Error: Failed to encrypt AES key!" << endl;
            return;
        }

        // 使用AES加密文件数据
        cout << "Encrypting file data with AES-256..." << endl;
        vector<unsigned char> encryptedData = aesEncrypt(aesKey, fileData, iv);
        if (encryptedData.empty()) {
            cout << "Error: Failed to encrypt file data!" << endl;
            return;
        }

        // 创建加密包
        EncryptedPackage package;
        package.iv = iv;
        package.encryptedAesKey = encryptedAesKey;
        package.encryptedData = encryptedData;
        package.originalSize = fileSize;

        // 保存加密包
        cout << "Saving encrypted package to: " << outputFilePath << endl;
        if (!saveEncryptedPackage(outputFilePath, package)) {
            cout << "Error: Failed to save encrypted package!" << endl;
            return;
        }

        // 验证文件是否成功保存
        ifstream verifyFile(outputFilePath);
        if (!verifyFile) {
            cout << "Error: Cannot verify saved file!" << endl;
            return;
        }
        verifyFile.seekg(0, ios::end);
        streampos savedSize = verifyFile.tellg();
        verifyFile.close();

        // 输出加密成功信息
        cout << "\n========================================" << endl;
        cout << "     Encryption Successful!     " << endl;
        cout << "========================================" << endl;
        cout << "Original file: " << inputFilePath << endl;
        cout << "Original size: " << fileSize << " bytes" << endl;
        cout << "Encrypted package saved to:" << endl;
        cout << "  " << outputFilePath << endl;
        cout << "Package size: " << savedSize << " bytes" << endl;

        cout << "\nEncryption details:" << endl;
        cout << "  - AES Key: " << aesKey.size() * 8 << " bits" << endl;
        cout << "  - IV: " << iv.size() * 8 << " bits" << endl;
        cout << "  - Encrypted AES Key: " << encryptedAesKey.size() << " bytes" << endl;
        cout << "  - Encrypted Data: " << encryptedData.size() << " bytes" << endl;
        cout << "========================================" << endl;
    }
}