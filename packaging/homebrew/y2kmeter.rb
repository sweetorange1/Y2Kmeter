cask "y2kmeter" do
  arch arm: "Apple-Silicon", intel: "Intel"

  version "3.9.0"
  sha256 arm:   "535c545ee6075bc9fd8accdf8dfdc43bc3118e8678e9244578566579d6618b66",
         intel: "19b6d7c2cdbb4213ed2779425489202eadf660729c8c5463095d52f827c6bb9d"

  url "https://github.com/sweetorange1/Y2Kmeter/releases/download/v#{version}/Y2Kmeter-#{version}-#{arch}.dmg"
  name "Y2Kmeter"
  desc "Open-source Y2K audio visualizer, desktop meter suite, Milkdrop, and VST3/AU plugin"
  homepage "https://github.com/sweetorange1/Y2Kmeter"

  livecheck do
    url :url
    strategy :github_latest
  end

  depends_on macos: ">= :monterey"

  on_arm do
    pkg "Y2Kmeter-3.9.0-macOS-Apple-Silicon-M-Series-arm64-f863dc41.pkg"
  end

  on_intel do
    pkg "Y2Kmeter-3.9.0-macOS-Intel-Mac-x86_64-f863dc41.pkg"
  end

  uninstall pkgutil: [
    "cn.iisaacbeats.y2kmeter.standalone",
    "cn.iisaacbeats.y2kmeter.plugins",
    "cn.iisaacbeats.y2kmeter.milkdrop",
  ]

  zap trash: [
    "~/Library/Application Support/Y2Kmeter",
    "~/Library/Preferences/cn.iisaacbeats.Y2Kmeter.plist",
    "~/Library/Caches/cn.iisaacbeats.Y2Kmeter",
  ]
end
