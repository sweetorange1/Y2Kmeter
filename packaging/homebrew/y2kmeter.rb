cask "y2kmeter" do
  version "3.7.0"
  sha256 "0000000000000000000000000000000000000000000000000000000000000000"

  url "https://github.com/sweetorange1/Y2Kmeter/releases/download/v#{version}/Y2Kmeter-#{version}-macOS.dmg"
  name "Y2Kmeter"
  desc "Open-source Y2K audio visualizer, desktop meter suite, Milkdrop, and VST3/AU plugin"
  homepage "https://github.com/sweetorange1/Y2Kmeter"

  livecheck do
    url :url
    strategy :github_latest
  end

  depends_on macos: ">= :monterey"

  pkg "Y2Kmeter-#{version}-macOS.pkg"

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
