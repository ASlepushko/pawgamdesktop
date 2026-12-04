# Pawgram Desktop updates

The stable client polls [the Pawgram update feed](https://paw.pawsoft.ru/telegram/update/desktop/current.json). The feed describes the latest version for each OS and CPU. The application verifies the package against the Pawgram update root embedded in the binary, then applies it on restart. The HTTPS server only needs public files.

For a new release, bump the app version using the existing desktop version files. Build with auto-update enabled. Keep the executable and its updater together in the Windows and Linux distributions. On macOS, the download can be named Pawgram.app, while the top-level bundle in the update payload must be named Telegram.app.

Build the Packer on the target OS so its payload matches that OS:

    cmake --build out --config Release --target Packer

From a staging directory with the release binaries, generate and verify the signed V2 file. On Linux, with version 7005002, run:

    /path/to/Release/Packer \
      -version 7005002 \
      -path Telegram -path Updater \
      -channel stable \
      -keys-loc /path/to/Telegram/Resources/update \
      -local-key /path/to/private/release.pem \
      -local-key-id pawgram-release-1

For Windows, pass Telegram.exe and Updater.exe, with the corresponding Packer switch -target win64 or -target winarm. On macOS, pass -path Telegram.app and select -arch x86_64 or -arch arm64. Use the same signed and packaged bundle that was verified for distribution.

Upload the resulting td-update file under /telegram/update/desktop/packages/ before changing current.json. After verifying the public bytes, set stable.released to the numeric build version and stable.link to /packages/ followed by the exact published filename. If the platform uses a QA entry, update stable.testing at the same time. Keep a versioned package URL immutable.

Keep the root signing key and release signing key on trusted signing storage. The root signs key manifests. The release key signs ordinary updates. Renew the signed manifest before its expiration on 4 December 2031.
