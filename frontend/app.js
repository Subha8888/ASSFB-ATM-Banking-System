const API =
  (location.protocol === "http:" ||
   location.protocol === "https:") &&
  location.port === "8080"
    ? "/api"
    : "https://assfb-atm-banking-system.onrender.com/api";

let currentAccount = null;
let currentCustomer = null;
let currentAdminRecordId = null;
let currentBankName = "ASSFB";
let isAdmin = false;
let historyMode = "mini"; // "mini" | "all" | "date"
let latestTransaction = null;
let allAdminAccounts = [];
let beneficiaryTimer = null;

const $ = (id) => document.getElementById(id);
const money = (n) =>
  new Intl.NumberFormat("en-IN", { style: "currency", currency: "INR" }).format(
    Number(n || 0)
  );

function escapeHtml(s) {
  return String(s ?? "").replace(/[&<>"']/g, (c) => ({
    "&": "&amp;",
    "<": "&lt;",
    ">": "&gt;",
    '"': "&quot;",
    "'": "&#39;",
  }[c]));
}

function showMsg(elId, text, isError = false) {
  const el = $(elId);
  if (!el) return;
  el.textContent = text;
  el.classList.remove("hidden", "success", "error");
  el.classList.add(isError ? "error" : "success");
}

function clearMsg(elId) {
  const el = $(elId);
  if (!el) return;
  el.textContent = "";
  el.classList.add("hidden");
  el.classList.remove("success", "error");
}

function todayLocalISO() {
  const d = new Date();
  const y = d.getFullYear();
  const m = String(d.getMonth() + 1).padStart(2, "0");
  const day = String(d.getDate()).padStart(2, "0");
  return `${y}-${m}-${day}`;
}

function applyBankName(name) {
  const clean = (name || "ASSFB").trim() || "ASSFB";
  currentBankName = clean;
  if ($("brandName")) $("brandName").textContent = clean;
  if ($("heroCardBank")) $("heroCardBank").textContent = clean;
  if ($("customerBankEyebrow"))
    $("customerBankEyebrow").textContent = `${clean.toUpperCase()} DIGITAL BANKING`;
}

async function api(path, options = {}) {
  let res;
  try {
    res = await fetch(API + path, {
      headers: { "Content-Type": "application/json" },
      ...options,
    });
  } catch {
    throw new Error(
      "Cannot reach ASSFB backend at http://localhost:8080. Start assfb_server.exe first."
    );
  }
  const data = await res.json().catch(() => ({ error: "Invalid server response" }));
  if (!res.ok) throw new Error(data.error || "Request failed");
  return data;
}

api("/bank")
  .then((d) => applyBankName(d.bank_name))
  .catch(() => {});

function showLogin(admin = false) {
  isAdmin = admin;
  $("modalTitle").textContent = admin ? "Administrator Login" : "Account Holder Login";
  $("modalEyebrow").textContent = admin ? "RESTRICTED ADMIN ACCESS" : "WELCOME BACK";
  $("modalDesc").textContent = admin
    ? "Sign in with your administrator ID and 4-digit PIN."
    : "Sign in using your account number and 4-digit PIN.";
  $("loginIdLabel").textContent = admin ? "Administrator ID" : "Account number";
  $("loginAccount").placeholder = admin ? "admin" : "e.g. 10010001";
  $("loginPin").value = "";
  $("loginAccount").value = "";
  $("demoHint").textContent = admin
    ? "Default Demo: Admin ID admin · PIN 9999"
    : "Demo: Account 10010001 (PIN 1234) or 10010002 (PIN 2222)";
  $("loginError").textContent = "";
  $("loginModal").classList.remove("hidden");
  setTimeout(() => $("loginAccount").focus(), 50);
}

$("homeLogin").onclick = () => showLogin(false);
$("customerStart").onclick = () => showLogin(false);
$("adminStart").onclick = () => showLogin(true);
$("closeModal").onclick = () => $("loginModal").classList.add("hidden");
$("loginModal").addEventListener("click", (e) => {
  if (e.target === $("loginModal")) $("loginModal").classList.add("hidden");
});

$("loginForm").onsubmit = async (e) => {
  e.preventDefault();
  $("loginError").textContent = "";
  try {
    const data = await api("/login", {
      method: "POST",
      body: JSON.stringify({
        account: $("loginAccount").value.trim(),
        pin: $("loginPin").value.trim(),
        admin: isAdmin,
      }),
    });
    $("loginModal").classList.add("hidden");
    $("home").classList.add("hidden");
    $("features").classList.add("hidden");
    $("security").classList.add("hidden");

    if (isAdmin) {
      currentAdminRecordId = data.id || null;
      clearMsg("adminMessage");
      $("adminPanel").classList.remove("hidden");
      await loadAdmin();
    } else {
      currentAccount = data.account;
      latestTransaction = null;
      historyMode = "mini";
      clearMsg("customerMessage");
      $("customerPanel").classList.remove("hidden");
      await loadCustomer();
    }
    window.scrollTo(0, 0);
  } catch (err) {
    $("loginError").textContent = err.message;
  }
};

/* ---------- Customer Portal ---------- */
function setHistoryModeButtons() {
  $("btnMiniStatement").classList.toggle("active", historyMode === "mini");
  $("btnAllHistory").classList.toggle("active", historyMode === "all");
}

function formatReceiptText(tx) {
  const acct = currentCustomer?.account || currentAccount;
  const holder = currentCustomer?.name || "Account Holder";
  const balAfter =
    tx.balance_after !== null && tx.balance_after !== undefined
      ? money(tx.balance_after)
      : money(currentCustomer?.balance ?? 0);
  const txnNo = tx.id ? `TXN-${String(tx.id).padStart(5, "0")}` : `TXN-${Date.now()}`;
  const signAmt = Number(tx.amount) >= 0 ? `+${money(tx.amount)}` : money(tx.amount);
  return [
    "========================================",
    `     ${currentBankName.toUpperCase()} — TRANSACTION RECEIPT`,
    "========================================",
    `Receipt / Txn ID : ${txnNo}`,
    `Date & Time      : ${tx.created_at || "-"}`,
    `Account Number   : ${acct}`,
    `Account Holder   : ${holder}`,
    `Transaction Type : ${tx.type}`,
    `Details          : ${tx.details || "-"}`,
    `Amount           : ${signAmt}`,
    `Balance After    : ${balAfter}`,
    "----------------------------------------",
    "Academic ATM Demo Receipt · Not valid for real banking.",
    "",
  ].join("\n");
}

function triggerDownload(filename, content) {
  const url = URL.createObjectURL(new Blob([content], { type: "text/plain;charset=utf-8" }));
  const a = document.createElement("a");
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  URL.revokeObjectURL(url);
}

async function fetchAndRenderTransactions() {
  setHistoryModeButtons();
  const params = new URLSearchParams({ account: currentAccount });
  const from = $("fromDate").value;
  const to = $("toDate").value;

  if (historyMode === "mini") {
    params.set("limit", "5");
  } else if (historyMode === "date") {
    if (from) params.set("from", from);
    if (to) params.set("to", to);
    params.set("limit", "200");
  } else {
    params.set("limit", "200");
  }

  const tx = await api(`/transactions?${params.toString()}`);
  const rows = tx.transactions || [];
  window.assfbTransactions = rows;
  if (!latestTransaction && rows.length > 0) {
    latestTransaction = rows[0];
  }
  $("downloadLatestReceipt").disabled = !latestTransaction;

  let credits = 0;
  let debits = 0;
  for (const r of rows) {
    const amt = Number(r.amount || 0);
    if (amt >= 0) credits += amt;
    else debits += Math.abs(amt);
  }

  if (historyMode === "mini") {
    $("historySummary").textContent = `Mini Statement: Showing latest ${rows.length} transaction(s).`;
  } else if (historyMode === "date") {
    const label =
      from && to && from !== to
        ? `${from} to ${to}`
        : from || to || "selected date";
    $("historySummary").textContent =
      `Date-wise History (${label}): ${rows.length} transaction(s) · Credits: ${money(credits)} · Debits: ${money(debits)}`;
  } else {
    $("historySummary").textContent =
      `Full History: ${rows.length} transaction(s) · Credits: ${money(credits)} · Debits: ${money(debits)}`;
  }

  $("transactionsBody").innerHTML = rows.length
    ? rows
        .map(
          (t, i) => `<tr>
            <td>#${escapeHtml(t.id ?? i + 1)}</td>
            <td>${escapeHtml(t.created_at)}</td>
            <td>${escapeHtml(t.type)}</td>
            <td>${escapeHtml(t.details || "—")}</td>
            <td class="${Number(t.amount) >= 0 ? "positive" : "negative"}">${Number(t.amount) >= 0 ? "+" : ""}${money(t.amount)}</td>
            <td>${t.balance_after !== null && t.balance_after !== undefined ? money(t.balance_after) : "—"}</td>
            <td><button class="receipt-btn" data-receipt="${i}" type="button">Download</button></td>
          </tr>`
        )
        .join("")
    : '<tr><td colspan="7">No transactions found for this view.</td></tr>';

  document.querySelectorAll("[data-receipt]").forEach((btn) => {
    btn.onclick = () => {
      const t = rows[Number(btn.dataset.receipt)];
      if (!t) return;
      triggerDownload(
        `ASSFB_Receipt_${currentAccount}_TXN${t.id || Date.now()}.txt`,
        formatReceiptText(t)
      );
      showMsg("customerMessage", `Receipt downloaded for transaction #${t.id || ""}.`);
    };
  });
}

async function loadCustomer() {
  const d = await api(`/account?account=${encodeURIComponent(currentAccount)}`);
  currentCustomer = d;
  applyBankName(d.bank_name || currentBankName);
  $("customerName").textContent = d.name;
  $("customerAccount").textContent = `Account ${d.account} · ${d.account_type || "Savings"}`;
  $("customerBalance").textContent = money(d.balance);

  $("profileAccount").textContent = d.account;
  $("profileName").textContent = d.name;
  $("profileType").textContent = d.account_type || "Savings";
  $("profileAddress").textContent = d.address || "—";
  $("profilePhone").textContent = d.phone || "—";
  $("profileEmail").textContent = d.email || "—";
  $("profileDob").textContent = d.dob || "—";
  $("accountOpened").textContent = "Account opening date: " + (d.created_at || "—");

  $("customerPhone").value = d.phone || "";
  $("customerEmail").value = d.email || "";

  await fetchAndRenderTransactions();
}

async function transaction(type, amount, to = "") {
  const result = await api("/transaction", {
    method: "POST",
    body: JSON.stringify({
      account: currentAccount,
      type,
      amount: Number(amount),
      to_account: to,
    }),
  });
  if (result.transaction) {
    latestTransaction = result.transaction;
    $("downloadLatestReceipt").disabled = false;
  }
  await loadCustomer();
  showMsg(
    "customerMessage",
    `${result.message} New available balance: ${money(result.balance)}.`
  );
}

$("depositForm").onsubmit = async (e) => {
  e.preventDefault();
  try {
    await transaction("deposit", $("depositAmount").value);
    e.target.reset();
  } catch (x) {
    showMsg("customerMessage", x.message, true);
  }
};

$("withdrawForm").onsubmit = async (e) => {
  e.preventDefault();
  try {
    await transaction("withdraw", $("withdrawAmount").value);
    e.target.reset();
  } catch (x) {
    showMsg("customerMessage", x.message, true);
  }
};

$("transferForm").onsubmit = async (e) => {
  e.preventDefault();
  try {
    await transaction(
      "transfer",
      $("transferAmount").value,
      $("toAccount").value.trim()
    );
    e.target.reset();
    $("beneficiaryPreview").textContent =
      "Enter account number to verify beneficiary name.";
  } catch (x) {
    showMsg("customerMessage", x.message, true);
  }
};

$("refreshBalance").onclick = async () => {
  try {
    await loadCustomer();
    const nowTime = new Date().toLocaleTimeString("en-IN");
    showMsg(
      "customerMessage",
      `Balance enquiry: Available balance for ${currentCustomer.account} is ${money(currentCustomer.balance)} (refreshed at ${nowTime}).`
    );
  } catch (e) {
    showMsg("customerMessage", e.message, true);
  }
};

$("downloadLatestReceipt").onclick = () => {
  if (!latestTransaction) {
    showMsg("customerMessage", "No transaction available for receipt yet.", true);
    return;
  }
  triggerDownload(
    `ASSFB_Receipt_${currentAccount}_TXN${latestTransaction.id || Date.now()}.txt`,
    formatReceiptText(latestTransaction)
  );
  showMsg(
    "customerMessage",
    `Downloaded receipt for ${latestTransaction.type} (#${latestTransaction.id || ""}).`
  );
};

$("btnMiniStatement").onclick = () => {
  historyMode = "mini";
  fetchAndRenderTransactions().catch((e) => showMsg("customerMessage", e.message, true));
};

$("btnAllHistory").onclick = () => {
  historyMode = "all";
  fetchAndRenderTransactions().catch((e) => showMsg("customerMessage", e.message, true));
};

$("applyDateFilter").onclick = () => {
  const from = $("fromDate").value;
  const to = $("toDate").value;
  if (!from && !to) {
    showMsg("customerMessage", "Select a date (or From/To dates) first.", true);
    return;
  }
  if (from && to && from > to) {
    showMsg("customerMessage", "From date cannot be after To date.", true);
    return;
  }
  historyMode = "date";
  fetchAndRenderTransactions().catch((e) => showMsg("customerMessage", e.message, true));
};

$("todayDateFilter").onclick = () => {
  const today = todayLocalISO();
  $("fromDate").value = today;
  $("toDate").value = today;
  historyMode = "date";
  fetchAndRenderTransactions().catch((e) => showMsg("customerMessage", e.message, true));
};

$("clearDateFilter").onclick = () => {
  $("fromDate").value = "";
  $("toDate").value = "";
  historyMode = "all";
  fetchAndRenderTransactions().catch((e) => showMsg("customerMessage", e.message, true));
};

$("downloadMiniStatement").onclick = async () => {
  try {
    const res = await api(
      `/transactions?account=${encodeURIComponent(currentAccount)}&limit=5`
    );
    const items = res.transactions || [];
    const lines = [
      "========================================================",
      `        ${currentBankName.toUpperCase()} — MINI STATEMENT (LAST 5)`,
      "========================================================",
      `Account Number  : ${currentCustomer.account}`,
      `Account Holder  : ${currentCustomer.name}`,
      `Account Type    : ${currentCustomer.account_type || "Savings"}`,
      `Available Bal   : ${money(currentCustomer.balance)}`,
      `Generated On    : ${new Date().toLocaleString("en-IN")}`,
      "--------------------------------------------------------",
      items.length ? "Date & Time          | Type       | Amount        | Details" : "No transactions found.",
    ];
    for (const t of items) {
      const signAmt = Number(t.amount) >= 0 ? `+${money(t.amount)}` : money(t.amount);
      lines.push(
        `${String(t.created_at || "").padEnd(20)} | ${String(t.type || "").padEnd(10)} | ${signAmt.padEnd(13)} | ${t.details || "-"}`
      );
    }
    lines.push("--------------------------------------------------------");
    lines.push("Academic demo mini statement — not valid for real banking.");
    triggerDownload(`ASSFB_Mini_Statement_${currentAccount}.txt`, lines.join("\n"));
    showMsg("customerMessage", "Mini Statement (last 5 transactions) downloaded.");
  } catch (e) {
    showMsg("customerMessage", e.message, true);
  }
};

$("changePinForm").onsubmit = async (e) => {
  e.preventDefault();
  const oldPin = $("oldPin").value.trim();
  const newPin = $("newCustomerPin").value.trim();
  if (!/^\d{4}$/.test(newPin)) {
    showMsg("customerMessage", "New ATM PIN must be exactly 4 numeric digits.", true);
    return;
  }
  try {
    const r = await api("/customer/change-pin", {
      method: "POST",
      body: JSON.stringify({
        account: currentAccount,
        old_pin: oldPin,
        new_pin: newPin,
      }),
    });
    showMsg("customerMessage", r.message);
    e.target.reset();
  } catch (x) {
    showMsg("customerMessage", x.message, true);
  }
};

$("contactForm").onsubmit = async (e) => {
  e.preventDefault();
  try {
    const r = await api("/customer/profile", {
      method: "POST",
      body: JSON.stringify({
        account: currentAccount,
        phone: $("customerPhone").value.trim(),
        email: $("customerEmail").value.trim(),
      }),
    });
    await loadCustomer();
    showMsg("customerMessage", r.message);
  } catch (x) {
    showMsg("customerMessage", x.message, true);
  }
};

async function verifyBeneficiary() {
  const acct = $("toAccount").value.trim();
  if (!acct) {
    $("beneficiaryPreview").textContent =
      "Enter account number to verify beneficiary name.";
    return;
  }
  if (acct === currentAccount) {
    $("beneficiaryPreview").textContent = "Cannot transfer to your own account.";
    return;
  }
  $("beneficiaryPreview").textContent = "Checking beneficiary…";
  try {
    const b = await api(`/beneficiary?account=${encodeURIComponent(acct)}`);
    $("beneficiaryPreview").textContent = `Beneficiary: ${b.name} · Account ${b.account}`;
  } catch (x) {
    $("beneficiaryPreview").textContent = x.message;
  }
}

$("toAccount").addEventListener("blur", verifyBeneficiary);
$("toAccount").addEventListener("input", () => {
  clearTimeout(beneficiaryTimer);
  beneficiaryTimer = setTimeout(verifyBeneficiary, 300);
});

$("customerLogout").onclick = () => location.reload();
$("adminLogout").onclick = () => location.reload();

/* ---------- Admin Portal ---------- */
function renderAdminAccounts(list) {
  const q = ($("adminSearch")?.value || "").trim().toLowerCase();
  const filtered = q
    ? list.filter((a) =>
        [a.account, a.name, a.address, a.phone, a.email, a.account_type]
          .join(" ")
          .toLowerCase()
          .includes(q)
      )
    : list;

  $("adminAccountsBody").innerHTML = filtered.length
    ? filtered
        .map(
          (a) => `<tr>
            <td>${escapeHtml(a.account)}</td>
            <td>${escapeHtml(a.name)}</td>
            <td>${escapeHtml(a.address)}</td>
            <td>${escapeHtml(a.phone || "—")}</td>
            <td>${escapeHtml(a.email || "—")}</td>
            <td>${escapeHtml(a.dob || "—")}</td>
            <td>${escapeHtml(a.account_type || "Savings")}</td>
            <td>${money(a.balance)}</td>
            <td><button class="small-btn" data-edit="${escapeHtml(a.account)}" type="button">Edit</button></td>
          </tr>`
        )
        .join("")
    : '<tr><td colspan="9">No matching account holders found.</td></tr>';

  document.querySelectorAll("[data-edit]").forEach((b) => {
    b.onclick = () => fillEdit(b.dataset.edit, allAdminAccounts);
  });
}

async function loadAdmin() {
  const profQuery = currentAdminRecordId
    ? `/admin/profile?id=${encodeURIComponent(currentAdminRecordId)}`
    : "/admin/profile";
  const [d, p, adm] = await Promise.all([
    api("/admin/accounts"),
    api(profQuery),
    api("/admin/admins"),
  ]);
  allAdminAccounts = d.accounts || [];
  const admins = adm.admins || [];
  if (!currentAdminRecordId && p.id) currentAdminRecordId = p.id;

  $("accountCount").textContent = allAdminAccounts.length;
  const totalBal = allAdminAccounts.reduce((s, a) => s + Number(a.balance || 0), 0);
  $("totalDeposits").textContent = money(totalBal);
  $("adminCount").textContent = admins.length;
  renderAdminAccounts(allAdminAccounts);

  $("adminsBody").innerHTML = admins.length
    ? admins
        .map((a) => {
          const isMe = Number(a.id) === Number(currentAdminRecordId);
          return `<tr>
            <td>${escapeHtml(a.admin_id)}${isMe ? '<span class="badge you">You</span>' : ""}</td>
            <td>${escapeHtml(a.name)}</td>
            <td>${escapeHtml(a.position)}</td>
            <td>${escapeHtml(a.address)}</td>
            <td>${escapeHtml(a.created_at || "—")}</td>
            <td><span class="badge">Full Admin</span></td>
          </tr>`;
        })
        .join("")
    : '<tr><td colspan="6">No administrators found.</td></tr>';

  $("adminId").value = p.admin_id || "admin";
  $("adminPin").value = "";
  $("adminName").value = p.name || "";
  $("adminAddress").value = p.address || "";
  $("adminPosition").value = p.position || "";
  $("bankName").value = p.bank_name || "ASSFB";

  $("adminHeaderMeta").textContent =
    `Signed in: ${p.name} · ${p.position} · ID: ${p.admin_id} · ${p.bank_name}`;
  $("summaryAdminId").textContent = p.admin_id || "admin";
  $("summaryAdminPos").textContent = p.position || "—";
  $("summaryAdminAddr").textContent = p.address || "—";
  applyBankName(p.bank_name || "ASSFB");
}

$("adminSearch").addEventListener("input", () => {
  renderAdminAccounts(allAdminAccounts);
});

function fillEdit(account, accounts) {
  const a = accounts.find((x) => x.account === account);
  if (!a) return;
  $("editAccountNo").value = a.account;
  $("editName").value = a.name || "";
  $("editAddress").value = a.address || "";
  $("editPhone").value = a.phone || "";
  $("editEmail").value = a.email || "";
  $("editDob").value = a.dob || "";
  $("editType").value = a.account_type || "Savings";
  $("editPin").value = "";

  const card = $("editAccountCard");
  card.classList.add("highlight");
  card.scrollIntoView({ behavior: "smooth", block: "center" });
  setTimeout(() => card.classList.remove("highlight"), 1800);
}

$("editAccountForm").onsubmit = async (e) => {
  e.preventDefault();
  const acct = $("editAccountNo").value.trim();
  if (!acct) {
    showMsg("adminMessage", "Click 'Edit' on a customer row above first.", true);
    return;
  }
  const newPin = $("editPin").value.trim();
  if (newPin && !/^\d{4}$/.test(newPin)) {
    showMsg("adminMessage", "Customer PIN must be exactly 4 numeric digits.", true);
    return;
  }
  try {
    const body = {
      account: acct,
      name: $("editName").value.trim(),
      address: $("editAddress").value.trim(),
      phone: $("editPhone").value.trim(),
      email: $("editEmail").value.trim(),
      dob: $("editDob").value,
      account_type: $("editType").value,
      pin: newPin,
    };
    const r = await api("/admin/update-account", {
      method: "POST",
      body: JSON.stringify(body),
    });
    $("editPin").value = "";
    await loadAdmin();
    showMsg("adminMessage", r.message);
  } catch (x) {
    showMsg("adminMessage", x.message, true);
  }
};

$("adminProfileForm").onsubmit = async (e) => {
  e.preventDefault();
  const aid = $("adminId").value.trim();
  const pin = $("adminPin").value.trim();
  if (!aid || /\s/.test(aid)) {
    showMsg("adminMessage", "Admin ID cannot be empty or contain spaces.", true);
    return;
  }
  if (pin && !/^\d{4}$/.test(pin)) {
    showMsg("adminMessage", "New Admin PIN must be exactly 4 numeric digits.", true);
    return;
  }
  try {
    const r = await api("/admin/profile", {
      method: "POST",
      body: JSON.stringify({
        id: currentAdminRecordId,
        admin_id: aid,
        pin,
        name: $("adminName").value.trim(),
        address: $("adminAddress").value.trim(),
        position: $("adminPosition").value.trim(),
        bank_name: $("bankName").value.trim(),
      }),
    });
    await loadAdmin();
    showMsg(
      "adminMessage",
      `${r.message} (Active Admin ID: ${r.admin_id}).`
    );
  } catch (x) {
    showMsg("adminMessage", x.message, true);
  }
};

$("createAdminForm").onsubmit = async (e) => {
  e.preventDefault();
  const aid = $("newAdminId").value.trim();
  const pin = $("newAdminPin").value.trim();
  if (!aid || /\s/.test(aid)) {
    showMsg("adminMessage", "New Admin ID cannot be empty or contain spaces.", true);
    return;
  }
  if (!/^\d{4}$/.test(pin)) {
    showMsg("adminMessage", "New Admin PIN must be exactly 4 numeric digits.", true);
    return;
  }
  try {
    const r = await api("/admin/create-admin", {
      method: "POST",
      body: JSON.stringify({
        admin_id: aid,
        pin,
        name: $("newAdminName").value.trim(),
        position: $("newAdminPosition").value.trim(),
        address: $("newAdminAddress").value.trim(),
        bank_name: $("bankName").value.trim() || currentBankName,
      }),
    });
    e.target.reset();
    await loadAdmin();
    showMsg(
      "adminMessage",
      `New administrator '${r.admin_id}' (${r.name}) added with full admin access.`
    );
  } catch (x) {
    showMsg("adminMessage", x.message, true);
  }
};

$("createAccountForm").onsubmit = async (e) => {
  e.preventDefault();
  const pin = $("newPin").value.trim();
  if (!/^\d{4}$/.test(pin)) {
    showMsg("adminMessage", "Temporary PIN must be exactly 4 numeric digits.", true);
    return;
  }
  try {
    const body = {
      account: $("newAccount").value.trim(),
      pin,
      name: $("newName").value.trim(),
      address: $("newAddress").value.trim(),
      phone: $("newPhone").value.trim(),
      email: $("newEmail").value.trim(),
      dob: $("newDob").value,
      account_type: $("newType").value,
      initial_balance: $("newBalance").value || "0",
    };
    const r = await api("/admin/create-account", {
      method: "POST",
      body: JSON.stringify(body),
    });
    e.target.reset();
    $("newBalance").value = "0";
    await loadAdmin();
    showMsg("adminMessage", r.message);
  } catch (x) {
    showMsg("adminMessage", x.message, true);
  }
};
