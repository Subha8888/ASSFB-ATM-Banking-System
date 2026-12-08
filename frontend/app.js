const API = "http://localhost:8080/api";
let currentAccount = null;
let isAdmin = false;
const $ = id => document.getElementById(id);
const money = n => new Intl.NumberFormat("en-IN",{style:"currency",currency:"INR"}).format(Number(n||0));
async function api(path, options={}) {
  const res = await fetch(API+path,{headers:{"Content-Type":"application/json"},...options});
  const data = await res.json().catch(()=>({error:"Invalid server response"}));
  if(!res.ok) throw new Error(data.error || "Request failed");
  return data;
}
function showLogin(admin=false){
  isAdmin=admin; $("modalTitle").textContent=admin?"Administrator Login":"Account Holder Login";
  $("modalEyebrow").textContent=admin?"RESTRICTED ADMIN ACCESS":"WELCOME BACK";
  $("modalDesc").textContent=admin?"Sign in with your administrator ID and PIN.":"Sign in using your account number and 4-digit PIN.";
  $("loginAccount").placeholder=admin?"admin":"e.g. 10010001";
  $("loginPin").value=""; $("loginAccount").value="";
  $("demoHint").textContent=admin?"Demo: Admin ID admin · PIN 9999":"Demo: Account 10010001 · PIN 1234";
  $("loginError").textContent=""; $("loginModal").classList.remove("hidden");
}
$("homeLogin").onclick=()=>showLogin(false); $("customerStart").onclick=()=>showLogin(false); $("adminStart").onclick=()=>showLogin(true);
$("closeModal").onclick=()=>$("loginModal").classList.add("hidden");
$("loginModal").addEventListener("click",e=>{if(e.target===$("loginModal"))$("loginModal").classList.add("hidden")});
$("loginForm").onsubmit=async e=>{
  e.preventDefault(); $("loginError").textContent="";
  try{
    const data=await api("/login",{method:"POST",body:JSON.stringify({account:$("loginAccount").value.trim(),pin:$("loginPin").value,admin:isAdmin})});
    $("loginModal").classList.add("hidden");
    if(isAdmin){$("adminPanel").classList.remove("hidden");$("home").classList.add("hidden");$("features").classList.add("hidden");$("security").classList.add("hidden");await loadAdmin();}
    else{currentAccount=data.account;$("customerPanel").classList.remove("hidden");$("home").classList.add("hidden");$("features").classList.add("hidden");$("security").classList.add("hidden");await loadCustomer();}
    window.scrollTo(0,0);
  }catch(err){$("loginError").textContent=err.message;}
};
async function loadCustomer(){
  const d=await api(`/account?account=${encodeURIComponent(currentAccount)}`);
  $("customerName").textContent=d.name;$("customerAccount").textContent="Account "+d.account;
  $("customerBalance").textContent=money(d.balance);
  $("profileType").textContent=d.account_type||"Savings";$("profileAddress").textContent=d.address||"—";
  $("profilePhone").textContent=d.phone||"—";$("profileEmail").textContent=d.email||"—";$("profileDob").textContent=d.dob||"—";
  $("accountOpened").textContent="Account opening date: "+(d.created_at||"—");
  $("customerPhone").value=d.phone||"";$("customerEmail").value=d.email||"";
  const tx=await api(`/transactions?account=${encodeURIComponent(currentAccount)}`);
  window.assfbTransactions=tx.transactions||[];renderTransactions();
}
function escapeHtml(s){return String(s??"").replace(/[&<>"']/g,c=>({"&":"&amp;","<":"&lt;",">":"&gt;",'"':"&quot;","'":"&#39;"}[c]));}
async function transaction(type,amount,to=""){
  const result=await api("/transaction",{method:"POST",body:JSON.stringify({account:currentAccount,type,amount:Number(amount),to_account:to})});
  $("customerMessage").textContent=result.message;await loadCustomer();
}
$("depositForm").onsubmit=async e=>{e.preventDefault();try{await transaction("deposit",$("depositAmount").value);e.target.reset()}catch(x){$("customerMessage").textContent=x.message}};
$("withdrawForm").onsubmit=async e=>{e.preventDefault();try{await transaction("withdraw",$("withdrawAmount").value);e.target.reset()}catch(x){$("customerMessage").textContent=x.message}};
$("transferForm").onsubmit=async e=>{e.preventDefault();try{await transaction("transfer",$("transferAmount").value,$("toAccount").value.trim());e.target.reset()}catch(x){$("customerMessage").textContent=x.message}};
$("refreshBalance").onclick=()=>loadCustomer().catch(e=>$("customerMessage").textContent=e.message);
$("customerLogout").onclick=()=>location.reload();$("adminLogout").onclick=()=>location.reload();
async function loadAdmin(){
  const d=await api("/admin/accounts");$("accountCount").textContent=d.accounts.length;
  $("adminAccountsBody").innerHTML=d.accounts.map(a=>`<tr><td>${escapeHtml(a.account)}</td><td>${escapeHtml(a.name)}</td><td>${escapeHtml(a.address)}</td><td>${escapeHtml(a.phone)}</td><td>${escapeHtml(a.email)}</td><td>${escapeHtml(a.dob)}</td><td>${escapeHtml(a.account_type)}</td><td>${money(a.balance)}</td><td><button class="small-btn" data-edit="${escapeHtml(a.account)}">Edit</button></td></tr>`).join("");
  document.querySelectorAll("[data-edit]").forEach(b=>b.onclick=()=>fillEdit(b.dataset.edit,d.accounts));
  const p=await api("/admin/profile");$("adminName").value=p.name;$("adminAddress").value=p.address;$("adminPosition").value=p.position;$("bankName").value=p.bank_name;
}
function fillEdit(account,accounts){const a=accounts.find(x=>x.account===account);$("editAccountNo").value=a.account;$("editName").value=a.name;$("editAddress").value=a.address;$("editPhone").value=a.phone||"";$("editEmail").value=a.email||"";$("editDob").value=a.dob||"";$("editType").value=a.account_type||"Savings";$("editPin").value="";document.querySelector(".edit-card").scrollIntoView({behavior:"smooth"});}
$("editAccountForm").onsubmit=async e=>{e.preventDefault();try{const body={account:$("editAccountNo").value,name:$("editName").value,address:$("editAddress").value,phone:$("editPhone").value,email:$("editEmail").value,dob:$("editDob").value,account_type:$("editType").value,pin:$("editPin").value};const r=await api("/admin/update-account",{method:"POST",body:JSON.stringify(body)});$("adminMessage").textContent=r.message;await loadAdmin()}catch(x){$("adminMessage").textContent=x.message}};
$("adminProfileForm").onsubmit=async e=>{e.preventDefault();try{const r=await api("/admin/profile",{method:"POST",body:JSON.stringify({name:$("adminName").value,address:$("adminAddress").value,position:$("adminPosition").value,bank_name:$("bankName").value})});$("adminMessage").textContent=r.message}catch(x){$("adminMessage").textContent=x.message}};

$("createAccountForm").onsubmit=async e=>{
 e.preventDefault();
 try{
  const body={account:$("newAccount").value.trim(),pin:$("newPin").value,name:$("newName").value.trim(),address:$("newAddress").value.trim(),phone:$("newPhone").value,email:$("newEmail").value,dob:$("newDob").value,account_type:$("newType").value};
  const r=await api("/admin/create-account",{method:"POST",body:JSON.stringify(body)});
  $("adminMessage").textContent=r.message;e.target.reset();await loadAdmin();
 }catch(x){$("adminMessage").textContent=x.message;}
};

function renderTransactions(){
 const date=$("transactionDate")?.value||"", all=window.assfbTransactions||[];
 const rows=date?all.filter(t=>String(t.created_at||"").slice(0,10)===date):all;
 $("transactionsBody").innerHTML=rows.length?rows.map((t,i)=>`<tr><td>${escapeHtml(t.created_at)}</td><td>${escapeHtml(t.type)}</td><td>${escapeHtml(t.details||"—")}</td><td class="${Number(t.amount)>=0?"positive":"negative"}">${money(t.amount)}</td><td><button class="receipt-btn" data-receipt="${i}">Receipt</button></td></tr>`).join(""):'<tr><td colspan="5">No transactions found.</td></tr>';
 document.querySelectorAll("[data-receipt]").forEach(btn=>btn.onclick=()=>{
  const t=rows[Number(btn.dataset.receipt)];
  const receipt=`ASSFB TRANSACTION RECEIPT\nAccount: ${currentAccount}\nDate: ${t.created_at}\nTransaction: ${t.type}\nDetails: ${t.details||"-"}\nAmount: ${money(t.amount)}\n\nAcademic demo receipt — not valid for real banking.`;
  const url=URL.createObjectURL(new Blob([receipt],{type:"text/plain"}));
  const a=document.createElement("a");a.href=url;a.download=`ASSFB_Receipt_${currentAccount}_${Date.now()}.txt`;a.click();URL.revokeObjectURL(url);
 });
}
$("transactionDate").addEventListener("change",renderTransactions);
$("clearDateFilter").onclick=()=>{$("transactionDate").value="";renderTransactions()};
$("changePinForm").onsubmit=async e=>{
 e.preventDefault();try{const r=await api("/customer/change-pin",{method:"POST",body:JSON.stringify({account:currentAccount,old_pin:$("oldPin").value,new_pin:$("newCustomerPin").value})});$("customerMessage").textContent=r.message;e.target.reset();}
 catch(x){$("customerMessage").textContent=x.message;}
};
$("contactForm").onsubmit=async e=>{
 e.preventDefault();try{const r=await api("/customer/profile",{method:"POST",body:JSON.stringify({account:currentAccount,phone:$("customerPhone").value,email:$("customerEmail").value})});$("customerMessage").textContent=r.message;await loadCustomer();}
 catch(x){$("customerMessage").textContent=x.message;}
};
$("toAccount").addEventListener("blur",async()=>{
 const acct=$("toAccount").value.trim();$("beneficiaryPreview").textContent="Checking beneficiary…";
 if(!acct){$("beneficiaryPreview").textContent="Enter account number to verify beneficiary name.";return;}
 try{const b=await api(`/beneficiary?account=${encodeURIComponent(acct)}`);$("beneficiaryPreview").textContent=`Beneficiary: ${b.name} · Account ${b.account}`;}
 catch(x){$("beneficiaryPreview").textContent=x.message;}
});
