cask "y2kmeter" do
  arch arm: "Apple-Silicon", intel: "Intel"

  version "3.9.1"
  sha256 arm:   "0b8eb75191d6edf461ae81b0a13e70afc13c6bfb2509d3df188335253984824f",
         intel: "a525ab495255e2fdaf6be8ea935d1cdd00d9f169124b2f901773751a05e8b35e"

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
    pkg "Y2Kmeter-3.9.1-macOS-Apple-Silicon-M-Series-arm64-c4057c5a.pkg"
  end

  on_intel do
    pkg "Y2Kmeter-3.9.1-macOS-Intel-Mac-x86_64-c4057c5a.pkg"
  end

  binary "/Applications/Y2Kmeter.app/Contents/MacOS/Y2Kmeter", target: "y2kmeter"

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
