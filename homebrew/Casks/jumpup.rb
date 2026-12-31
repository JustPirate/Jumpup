cask "jumpup" do
  version "1.0.0"
  sha256 "9bc830ff9a2e238b72c17a9f4d969fca9764adcbf51ec2a18251f5b82aeefe5e"

  url "https://github.com/JustPirate/Jumpup/releases/download/v#{version}/jumpup-1.0.0-macos-arm64.dmg"
  name "JumpUp"
  desc "Multi-WAN BitTorrent client"
  homepage "https://justpirate.github.io/Jumpup/"

  app "JumpUp.app"
end
