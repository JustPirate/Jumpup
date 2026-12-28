Name:           jumpup
Version:        1.0.0
Release:        1%{?dist}
Summary:        Multi-WAN BitTorrent client that aggregates bandwidth across network interfaces

License:        GPL-2.0-only
URL:            https://github.com/JustPirate/Jumpup
Source0:        %{url}/archive/refs/tags/v%{version}/%{name}-%{version}.tar.gz

BuildRequires:  gcc-c++
BuildRequires:  cmake >= 3.22
BuildRequires:  ninja-build
BuildRequires:  pkgconf-pkg-config
BuildRequires:  boost-devel
BuildRequires:  rb_libtorrent-devel
BuildRequires:  libmnl-devel
BuildRequires:  nftables-devel
BuildRequires:  tomlplusplus-devel
BuildRequires:  systemd-devel
BuildRequires:  systemd-rpm-macros
BuildRequires:  openssl-devel
BuildRequires:  zlib-devel

Requires:       rb_libtorrent
Requires:       libmnl
Requires:       nftables
Requires:       tomlplusplus
Requires:       polkit
Requires:       iproute
Requires:       systemd-libs
Requires:       curl
Requires:       xdg-utils
Requires:       hicolor-icon-theme

Recommends:     zenity
Recommends:     mptcpd
Recommends:     libnotify

%description
JumpUp is a Multi-WAN BitTorrent client for Linux that distributes peer
connections across multiple simultaneous network interfaces (Ethernet, Wi-Fi,
USB tethering, 4G/5G) using policy-based routing, nftables anti-leak rules,
and a privilege-separated network helper.

%prep
%autosetup -n Jumpup-%{version}

%build
%cmake -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DJUMPUP_ENABLE_ENGINE=ON \
    -DJUMPUP_BUILD_TESTS=OFF \
    -DJUMPUP_SYSTEMD_SYSTEM_UNIT_DIR=lib/systemd/system \
    -DJUMPUP_SYSTEMD_USER_UNIT_DIR=lib/systemd/user \
    -DJUMPUP_SYSTEMD_SYSUSERS_DIR=lib/sysusers.d
%cmake_build

%install
%cmake_install
rm -f %{buildroot}%{_datadir}/licenses/%{name}/LICENSE
rm -f %{buildroot}%{_datadir}/licenses/%{name}/THIRD_PARTY_NOTICES.md
rmdir %{buildroot}%{_datadir}/licenses/%{name} 2>/dev/null || true

%post
# Security note: jumpup-nethelper.socket uses SocketGroup=jumpup and
# SocketMode=0660 to restrict socket access to root and 'jumpup' group members.
# %%systemd_post follows Fedora vendor presets (disabled by default) and never
# force-enables or force-starts the socket unconditionally. Out of the box,
# jumpup uses Polkit (pkexec). Admins may opt in via:
#   sudo usermod -aG jumpup "$USER"   # then log out and back in
#   sudo systemctl enable --now jumpup-nethelper.socket
#   systemctl --user enable --now jumpup.service
getent group jumpup >/dev/null 2>&1 || systemd-sysusers %{_prefix}/lib/sysusers.d/jumpup.conf >/dev/null 2>&1 || groupadd -r jumpup >/dev/null 2>&1 || :
%systemd_post jumpup-nethelper.socket jumpup-nethelper.service
%systemd_user_post jumpup.service

%preun
%systemd_preun jumpup-nethelper.socket jumpup-nethelper.service
%systemd_user_preun jumpup.service

%postun
%systemd_postun_with_restart jumpup-nethelper.socket jumpup-nethelper.service

%files
%license LICENSE THIRD_PARTY_NOTICES.md
%doc README.md
%{_bindir}/jumpup
%{_bindir}/jumpup-launch
%{_libdir}/libjumpup_steer.so
%dir %{_libexecdir}/jumpup
%{_libexecdir}/jumpup/jumpup-nethelper
%{_prefix}/lib/systemd/system/jumpup-nethelper.socket
%{_prefix}/lib/systemd/system/jumpup-nethelper.service
%{_prefix}/lib/systemd/user/jumpup.service
%{_prefix}/lib/sysusers.d/jumpup.conf
%{_datadir}/polkit-1/actions/org.jumpup.nethelper.policy
%{_datadir}/applications/jumpup.desktop
%{_datadir}/icons/hicolor/scalable/apps/jumpup.svg

%changelog
* Sat Dec 26 2026 vijaygovindBiju <vijaygovindbiju@gmail.com> - 1.0.0-1
- JumpUp v1.0.0 Linux x86_64 General Availability release

* Fri Dec 11 2026 vijaygovindBiju <vijaygovindbiju@gmail.com> - 0.1.0-1
- Initial Fedora RPM package for JumpUp 0.1.0
