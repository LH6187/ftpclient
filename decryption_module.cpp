#include "decryption_module.h"
#include <iostream>
#include <fstream>
#include <string>
#include <vector>
#include <windows.h>
#include <wincrypt.h>
#include <commdlg.h>
#include <algorithm>
#include <direct.h>

#pragma comment(lib, "crypt32.lib")

using namespace std;

namespace DecryptionModule {

    // 加密包结构（与加密模块保持一致）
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
            cout << "Error: Cannot open key file: " << filename << endl;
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
            cout << "Error: No key data found in file" << endl;
            return vector<unsigned char>();
        }

        return base64Decode(base64Key);
    }

    // RSA私钥解密
    static vector<unsigned char> rsaDecrypt(const vector<unsigned char>& privateKeyBlob,
        const vector<unsigned char>& encryptedData) {
        vector<unsigned char> decryptedData;
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;

        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            cout << "Error: Failed to acquire crypto context" << endl;
            return decryptedData;
        }

        // 导入私钥
        if (!CryptImportKey(hProv, privateKeyBlob.data(), privateKeyBlob.size(),
            0, 0, &hKey)) {
            cout << "Error: Failed to import private key" << endl;
            CryptReleaseContext(hProv, 0);
            return decryptedData;
        }

        // 准备解密数据
        DWORD encryptedSize = encryptedData.size();
        vector<unsigned char> tempData = encryptedData;

        // 执行解密
        if (!CryptDecrypt(hKey, 0, TRUE, 0, tempData.data(), &encryptedSize)) {
            cout << "Error: Failed to decrypt data with private key" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return decryptedData;
        }

        decryptedData.assign(tempData.begin(), tempData.begin() + encryptedSize);

        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return decryptedData;
    }

    // AES解密
    static vector<unsigned char> aesDecrypt(const vector<unsigned char>& key,
        const vector<unsigned char>& encryptedData,
        const vector<unsigned char>& iv) {
        vector<unsigned char> decryptedData;
        HCRYPTPROV hProv = 0;
        HCRYPTKEY hKey = 0;

        if (!CryptAcquireContext(&hProv, NULL, NULL, PROV_RSA_AES, 0)) {
            cout << "Error: Failed to acquire crypto context" << endl;
            return decryptedData;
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
            cout << "Error: Failed to import AES key" << endl;
            CryptReleaseContext(hProv, 0);
            return decryptedData;
        }

        // 设置IV
        if (!CryptSetKeyParam(hKey, KP_IV, iv.data(), 0)) {
            cout << "Error: Failed to set IV" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return decryptedData;
        }

        // 准备解密数据
        DWORD encryptedSize = encryptedData.size();
        decryptedData = encryptedData;

        // 执行解密
        if (!CryptDecrypt(hKey, 0, TRUE, 0, decryptedData.data(), &encryptedSize)) {
            cout << "Error: Failed to decrypt data with AES key" << endl;
            CryptDestroyKey(hKey);
            CryptReleaseContext(hProv, 0);
            return vector<unsigned char>();
        }

        decryptedData.resize(encryptedSize);
        CryptDestroyKey(hKey);
        CryptReleaseContext(hProv, 0);

        return decryptedData;
    }

    // 从文件加载加密包
    static EncryptedPackage loadEncryptedPackage(const string& filename) {
        EncryptedPackage package;
        ifstream file(filename, ios::binary);

        if (!file) {
            cout << "Error: Cannot open encrypted package file: " << filename << endl;
            return package;
        }

        try {
            // 读取IV大小和IV
            size_t ivSize;
            file.read(reinterpret_cast<char*>(&ivSize), sizeof(ivSize));
            if (file.gcount() != sizeof(ivSize)) {
                cout << "Error: Failed to read IV size" << endl;
                return package;
            }

            package.iv.resize(ivSize);
            file.read(reinterpret_cast<char*>(package.iv.data()), ivSize);
            if (file.gcount() != ivSize) {
                cout << "Error: Failed to read IV data" << endl;
                return package;
            }

            // 读取加密的AES密钥大小和密钥
            size_t keySize;
            file.read(reinterpret_cast<char*>(&keySize), sizeof(keySize));
            if (file.gcount() != sizeof(keySize)) {
                cout << "Error: Failed to read encrypted key size" << endl;
                return package;
            }

            package.encryptedAesKey.resize(keySize);
            file.read(reinterpret_cast<char*>(package.encryptedAesKey.data()), keySize);
            if (file.gcount() != keySize) {
                cout << "Error: Failed to read encrypted key data" << endl;
                return package;
            }

            // 读取原始文件大小
            file.read(reinterpret_cast<char*>(&package.originalSize), sizeof(package.originalSize));
            if (file.gcount() != sizeof(package.originalSize)) {
                cout << "Error: Failed to read original file size" << endl;
                return package;
            }

            // 读取加密的文件数据大小和数据
            size_t dataSize;
            file.read(reinterpret_cast<char*>(&dataSize), sizeof(dataSize));
            if (file.gcount() != sizeof(dataSize)) {
                cout << "Error: Failed to read encrypted data size" << endl;
                return package;
            }

            package.encryptedData.resize(dataSize);
            file.read(reinterpret_cast<char*>(package.encryptedData.data()), dataSize);
            if (file.gcount() != dataSize) {
                cout << "Error: Failed to read encrypted data" << endl;
                return package;
            }

            cout << "Package loaded successfully:" << endl;
            cout << "  - IV size: " << package.iv.size() << " bytes" << endl;
            cout << "  - Encrypted AES Key size: " << package.encryptedAesKey.size() << " bytes" << endl;
            cout << "  - Encrypted Data size: " << package.encryptedData.size() << " bytes" << endl;
            cout << "  - Original file size: " << package.originalSize << " bytes" << endl;

        }
        catch (const exception& e) {
            cout << "Error: Failed to read encrypted package: " << e.what() << endl;
            package.iv.clear();
            package.encryptedAesKey.clear();
            package.encryptedData.clear();
        }

        file.close();
        return package;
    }

    // 选择文件对话框 - 改进版本，使用通配符显示所有文件
    static string selectFileDialog(const string& title, const string& filter) {
        OPENFILENAMEA ofn;
        char fileName[MAX_PATH] = "";

        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;

        // 使用更宽松的过滤器
        string filterStr = filter;
        ofn.lpstrFilter = filterStr.c_str();

        ofn.lpstrFile = fileName;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = title.c_str();
        ofn.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

        if (GetOpenFileNameA(&ofn)) {
            return string(fileName);
        }
        return "";
    }

    // 保存文件对话框
    static string saveFileDialog(const string& title, const string& filter) {
        OPENFILENAMEA ofn;
        char fileName[MAX_PATH] = "";

        ZeroMemory(&ofn, sizeof(ofn));
        ofn.lStructSize = sizeof(ofn);
        ofn.hwndOwner = NULL;
        ofn.lpstrFilter = filter.c_str();
        ofn.lpstrFile = fileName;
        ofn.nMaxFile = MAX_PATH;
        ofn.lpstrTitle = title.c_str();
        ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

        if (GetSaveFileNameA(&ofn)) {
            return string(fileName);
        }
        return "";
    }

    // 获取文件扩展名
    static string getFileExtension(const string& filename) {
        size_t dotPos = filename.find_last_of('.');
        if (dotPos != string::npos) {
            return filename.substr(dotPos);
        }
        return "";
    }

    // 移除.encrypted扩展名
    static string removeEncryptedExtension(const string& filename) {
        string ext = getFileExtension(filename);
        if (ext == ".encrypted") {
            return filename.substr(0, filename.length() - 10); // 移除".encrypted"
        }
        return filename + ".decrypted";
    }

    // 列出当前目录下的所有.encrypted文件
    static void listEncryptedFiles() {
        cout << "\nSearching for .encrypted files in current directory..." << endl;

        WIN32_FIND_DATAA findData;
        HANDLE hFind = FindFirstFileA("*.encrypted", &findData);

        if (hFind == INVALID_HANDLE_VALUE) {
            cout << "No .encrypted files found in current directory." << endl;
            return;
        }

        cout << "\nFound .encrypted files:" << endl;
        int count = 0;
        do {
            if (!(findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                count++;
                cout << "  " << count << ". " << findData.cFileName << endl;
            }
        } while (FindNextFileA(hFind, &findData));

        FindClose(hFind);

        if (count == 0) {
            cout << "No .encrypted files found in current directory." << endl;
        }
        else {
            cout << "\nTotal: " << count << " .encrypted file(s) found." << endl;
        }
    }

    // 显示当前目录
    static void showCurrentDirectory() {
        char buffer[FILENAME_MAX];
        _getcwd(buffer, FILENAME_MAX);
        cout << "\nCurrent directory: " << buffer << endl;
    }

    // 主函数 - 选项4的入口
    void run() {
        cout << "\n=== File Decryption (Option 4) ===" << endl;
        cout << "This will decrypt a file using a private key.\n" << endl;

        // 显示当前目录
        showCurrentDirectory();

        // 列出所有可用的.encrypted文件
        listEncryptedFiles();
        cout << endl;

        // 选择私钥文件
        cout << "Step 1: Please select the private key file (PEM format)..." << endl;
        string privateKeyPath = selectFileDialog("Select Private Key File",
            "PEM Files\0*.pem\0All Files\0*.*\0");

        if (privateKeyPath.empty()) {
            cout << "No private key file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected private key: " << privateKeyPath << endl;

        // 加载私钥
        cout << "\nLoading private key..." << endl;
        vector<unsigned char> privateKeyBlob = loadKeyFromFile(privateKeyPath);
        if (privateKeyBlob.empty()) {
            cout << "Error: Failed to load private key!" << endl;
            return;
        }
        cout << "Private key loaded successfully." << endl;

        // 选择加密包文件 - 使用更宽松的过滤器
        cout << "\nStep 2: Please select the encrypted package file (*.encrypted)..." << endl;
        cout << "Note: If you don't see the file in the dialog, try typing the filename directly." << endl;
        cout << "      You can also select 'All Files' from the file type dropdown." << endl;

        // 使用更宽松的过滤器，确保显示所有文件
        // 重要：使用 "*.*" 作为主过滤器，这样所有文件都会显示
        string packagePath = selectFileDialog("Select Encrypted Package",
            "All Files\0*.*\0Encrypted Files\0*.encrypted\0\0");

        if (packagePath.empty()) {
            cout << "No package file selected. Operation cancelled." << endl;
            return;
        }
        cout << "Selected package: " << packagePath << endl;

        // 验证文件是否存在
        ifstream testFile(packagePath);
        if (!testFile) {
            cout << "Error: Selected file does not exist or cannot be accessed!" << endl;
            return;
        }
        testFile.close();

        // 验证文件扩展名
        string ext = getFileExtension(packagePath);
        if (ext != ".encrypted") {
            cout << "Warning: Selected file does not have .encrypted extension!" << endl;
            cout << "Proceeding anyway..." << endl;
        }

        // 加载加密包
        cout << "\nLoading encrypted package..." << endl;
        EncryptedPackage package = loadEncryptedPackage(packagePath);

        if (package.iv.empty() || package.encryptedAesKey.empty() || package.encryptedData.empty()) {
            cout << "Error: Invalid or corrupted encrypted package!" << endl;
            return;
        }

        // 解密AES密钥
        cout << "\nDecrypting AES key with RSA private key..." << endl;
        vector<unsigned char> aesKey = rsaDecrypt(privateKeyBlob, package.encryptedAesKey);

        if (aesKey.empty()) {
            cout << "Error: Failed to decrypt AES key! The private key may not match." << endl;
            return;
        }
        cout << "AES key decrypted successfully. Size: " << aesKey.size() << " bytes" << endl;

        // 解密文件数据
        cout << "Decrypting file data with AES key..." << endl;
        vector<unsigned char> decryptedData = aesDecrypt(aesKey, package.encryptedData, package.iv);

        if (decryptedData.empty()) {
            cout << "Error: Failed to decrypt file data!" << endl;
            return;
        }

        // 验证解密后的数据大小
        cout << "Decryption complete. Decrypted size: " << decryptedData.size() << " bytes" << endl;

        if (decryptedData.size() != package.originalSize) {
            cout << "Warning: Decrypted data size (" << decryptedData.size()
                << " bytes) does not match original size (" << package.originalSize << " bytes)" << endl;
        }
        else {
            cout << "Size verification: PASSED" << endl;
        }

        // 生成默认输出文件名
        string defaultOutput = removeEncryptedExtension(packagePath);
        cout << "\nDefault output file: " << defaultOutput << endl;

        // 选择输出文件位置
        cout << "Step 3: Please select where to save the decrypted file..." << endl;
        string outputFilePath = saveFileDialog("Save Decrypted File As", "All Files\0*.*\0");

        if (outputFilePath.empty()) {
            outputFilePath = defaultOutput;
            cout << "Using default path: " << outputFilePath << endl;
        }

        // 保存解密后的文件
        cout << "Saving decrypted file to: " << outputFilePath << endl;
        ofstream outputFile(outputFilePath, ios::binary);
        if (!outputFile) {
            cout << "Error: Cannot create output file!" << endl;
            return;
        }

        outputFile.write(reinterpret_cast<const char*>(decryptedData.data()), decryptedData.size());
        outputFile.close();

        // 验证文件是否成功保存
        ifstream verifyFile(outputFilePath, ios::binary | ios::ate);
        if (!verifyFile) {
            cout << "Error: Cannot verify saved file!" << endl;
            return;
        }
        streampos savedSize = verifyFile.tellg();
        verifyFile.close();

        // 输出解密成功信息
        cout << "\n========================================" << endl;
        cout << "     Decryption Successful!     " << endl;
        cout << "========================================" << endl;
        cout << "Original encrypted package: " << packagePath << endl;
        cout << "Decrypted file saved to:" << endl;
        cout << "  " << outputFilePath << endl;
        cout << "Decrypted file size: " << savedSize << " bytes" << endl;

        cout << "\nDecryption details:" << endl;
        cout << "  - AES Key: " << aesKey.size() * 8 << " bits" << endl;
        cout << "  - IV: " << package.iv.size() * 8 << " bits" << endl;
        cout << "  - Decrypted data size: " << decryptedData.size() << " bytes" << endl;

        if (decryptedData.size() == package.originalSize) {
            cout << "  - Verification: PASSED (size matches)" << endl;
        }
        else {
            cout << "  - Verification: FAILED (size mismatch)" << endl;
        }
        cout << "========================================" << endl;
    }
}