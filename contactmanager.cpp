// contactmanager.cpp
// compile: g++ contactmanager.cpp -o contactmanager -std=c++17 -pthread

#include <iostream>
#include <vector>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <mutex>

#include "httplib.h"
#include "nlohmann/json.hpp"

using namespace std;
using json = nlohmann::json;
using namespace httplib;

std::mutex file_mutex; // guard file operations

// ---------- Your existing Contact class (unchanged) ----------
class Contact {
    int id;
    string name;
    string phone;
    string email;

public:
    Contact() : id(0), name(""), phone(""), email("") {}
    Contact(int id, const string &name, const string &phone, const string &email)
        : id(id), name(name), phone(phone), email(email) {}

    int getId() const { return id; }
    string getName() const { return name; }
    string getPhone() const { return phone; }
    string getEmail() const { return email; }

    void setName(const string &n) { name = n; }
    void setPhone(const string &p) { phone = p; }
    void setEmail(const string &e) { email = e; }

    // Convert contact to a single line for file storage
    string serialize() const {
        stringstream ss;
        ss << id << "|" << name << "|" << phone << "|" << email;
        return ss.str();
    }

    // Parse from file line
    static Contact deserialize(const string &line) {
        stringstream ss(line);
        string item;
        vector<string> parts;

        while (getline(ss, item, '|')) {
            parts.push_back(item);
        }

        if (parts.size() != 4) {
            return Contact();
        }

        int id_ = stoi(parts[0]);
        return Contact(id_, parts[1], parts[2], parts[3]);
    }

    void display() const {
        cout << left << setw(5) << id
             << left << setw(20) << name
             << left << setw(15) << phone
             << left << setw(25) << email << endl;
    }

    // helper to get as json
    json to_json() const {
        return json{{"id", id}, {"name", name}, {"phone", phone}, {"email", email}};
    }
};

// ---------- ContactManager (mostly unchanged) ----------
class ContactManager {
    vector<Contact> contacts;
    string filename;
    int nextId;

public:
    ContactManager(const string &file) : filename(file), nextId(1) {
        loadFromFile();
    }

    void loadFromFile() {
        std::lock_guard<std::mutex> lk(file_mutex);
        contacts.clear();
        ifstream fin(filename);
        if (!fin.is_open()) {
            // No file yet
            return;
        }

        string line;
        int maxId = 0;

        while (getline(fin, line)) {
            if (line.empty()) continue;
            Contact c = Contact::deserialize(line);
            contacts.push_back(c);
            if (c.getId() > maxId) {
                maxId = c.getId();
            }
        }
        fin.close();
        nextId = maxId + 1;
    }

    void saveToFile() {
        std::lock_guard<std::mutex> lk(file_mutex);
        ofstream fout(filename, ios::trunc);
        for (const auto &c : contacts) {
            fout << c.serialize() << "\n";
        }
        fout.close();
    }

    // original console add (kept) - you can keep for local console testing
    void addContactConsole() {
        string name, phone, email;
        cin.ignore(numeric_limits<streamsize>::max(), '\n');
        cout << "Enter name: ";
        getline(cin, name);
        cout << "Enter phone: ";
        getline(cin, phone);
        cout << "Enter email: ";
        getline(cin, email);
        Contact c(nextId++, name, phone, email);
        contacts.push_back(c);
        saveToFile();
        cout << "Contact added successfully.\n";
    }

    // New helper: add by data (used by HTTP)
    Contact addContact(const string &name, const string &phone, const string &email) {
        Contact c(nextId++, name, phone, email);
        contacts.push_back(c);
        saveToFile();
        return c;
    }

    vector<Contact> getAll() const {
        return contacts;
    }

    Contact* findById(int id) {
        for (auto &c : contacts) {
            if (c.getId() == id) return &c;
        }
        return nullptr;
    }

    bool updateContact(int id, const string &name, const string &phone, const string &email) {
        Contact* c = findById(id);
        if (!c) return false;
        if (!name.empty()) c->setName(name);
        if (!phone.empty()) c->setPhone(phone);
        if (!email.empty()) c->setEmail(email);
        saveToFile();
        return true;
    }

    bool deleteContact(int id) {
        auto it = remove_if(contacts.begin(), contacts.end(), [id](const Contact &c){ return c.getId() == id; });
        if (it == contacts.end()) return false;
        contacts.erase(it, contacts.end());
        saveToFile();
        return true;
    }

    vector<Contact> search(const string &query) {
        vector<Contact> out;
        string q = query;
        for (auto &ch : q) ch = tolower(ch);
        for (const auto &c : contacts) {
            string name = c.getName();
            string phone = c.getPhone();
            string nameLower = name;
            for (auto &ch : nameLower) ch = tolower(ch);
            if (nameLower.find(q) != string::npos || phone.find(query) != string::npos) {
                out.push_back(c);
            }
        }
        return out;
    }
};

// -------------------- Helper to convert vector to json --------------------
json contacts_to_json(const vector<Contact> &list) {
    json arr = json::array();
    for (const auto &c : list) arr.push_back(c.to_json());
    return arr;
}

// -------------------- Server wiring --------------------
int main() {
    ContactManager manager("contacts.txt");
    Server svr;

    // OPTIONS for CORS preflight
    svr.Options(".*", [](const Request& req, Response& res){
        res.set_header("Access-Control-Allow-Origin", "*");
        res.set_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS");
        res.set_header("Access-Control-Allow-Headers", "Content-Type");
        res.status = 200;
        res.set_content("OK", "text/plain");
    });

    // GET /contacts
    svr.Get("/contacts", [&](const Request& req, Response& res){
        auto all = manager.getAll();
        res.set_header("Access-Control-Allow-Origin", "*");
        res.set_content(contacts_to_json(all).dump(), "application/json");
    });

    // GET /contacts/search?q=...
    svr.Get(R"(/contacts/search)", [&](const Request& req, Response& res){
        string q = req.get_param_value("q");
        auto found = manager.search(q);
        res.set_header("Access-Control-Allow-Origin", "*");
        res.set_content(contacts_to_json(found).dump(), "application/json");
    });

    // POST /contacts  (JSON body: {name,phone,email})
    svr.Post("/contacts", [&](const Request& req, Response& res){
        res.set_header("Access-Control-Allow-Origin", "*");
        try {
            auto body = json::parse(req.body);
            string name = body.value("name", "");
            string phone = body.value("phone", "");
            string email = body.value("email", "");
            if (name.empty() || phone.empty() || email.empty()) {
                res.status = 400;
                res.set_content(R"({"error":"name,phone,email required"})", "application/json");
                return;
            }
            Contact c = manager.addContact(name, phone, email);
            json out = c.to_json();
            res.status = 201;
            res.set_content(out.dump(), "application/json");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error":"invalid json"})", "application/json");
        }
    });

    // PUT /contacts/{id}
    svr.Put(R"(/contacts/(\d+))", [&](const Request& req, Response& res){
        res.set_header("Access-Control-Allow-Origin", "*");
        int id = stoi(req.matches[1]);
        try {
            auto body = json::parse(req.body);
            string name = body.value("name", "");
            string phone = body.value("phone", "");
            string email = body.value("email", "");
            bool ok = manager.updateContact(id, name, phone, email);
            if (!ok) {
                res.status = 404;
                res.set_content(R"({"error":"not found"})", "application/json");
                return;
            }
            res.set_content(R"({"ok":true})", "application/json");
        } catch (...) {
            res.status = 400;
            res.set_content(R"({"error":"invalid json"})", "application/json");
        }
    });

    // DELETE /contacts/{id}
    svr.Delete(R"(/contacts/(\d+))", [&](const Request& req, Response& res){
        res.set_header("Access-Control-Allow-Origin", "*");
        int id = stoi(req.matches[1]);
        bool ok = manager.deleteContact(id);
        if (!ok) {
            res.status = 404;
            res.set_content(R"({"error":"not found"})", "application/json");
            return;
        }
        res.set_content(R"({"ok":true})", "application/json");
    });


    // GET /contacts/html  -> returns a pretty HTML page of contacts
svr.Get("/contacts/html", [&](const Request& req, Response& res){
    auto all = manager.getAll();
    res.set_header("Access-Control-Allow-Origin", "*");
    res.set_header("Content-Type", "text/html; charset=utf-8");

    std::ostringstream html;
    html << "<!doctype html><html><head><meta charset='utf-8'><title>Contacts</title>"
         << "<meta name='viewport' content='width=device-width,initial-scale=1'>"
         << "<style>"
         << "body{font-family:Arial,Helvetica,sans-serif;background:#f4f6f8;padding:22px}"
         << ".wrap{max-width:1000px;margin:0 auto}"
         << "h1{margin-bottom:6px}"
         << ".count{color:#666;margin-bottom:16px}"
         << ".grid{display:grid;grid-template-columns:repeat(auto-fill,minmax(280px,1fr));gap:14px}"
         << ".card{background:#fff;border-radius:10px;padding:14px;box-shadow:0 6px 18px rgba(0,0,0,0.06)}"
         << ".name{font-size:16px;font-weight:700;margin-bottom:6px}"
         << ".meta{color:#333;margin:2px 0;font-size:14px}"
         << ".small{color:#777;font-size:13px;margin-top:8px}"
         << ".actions{margin-top:10px;display:flex;gap:8px}"
         << ".btn{padding:6px 8px;border-radius:6px;border:0;cursor:pointer}"
         << ".btn-edit{background:#0b74ff;color:#fff}"
         << ".btn-del{background:#ff5c5c;color:#fff}"
         << "@media(max-width:480px){.grid{grid-template-columns:1fr}}"
         << "</style></head><body><div class='wrap'>"
         << "<h1>Contacts</h1>"
         << "<div class='count'>Total contacts: " << all.size() << "</div>"
         << "<div class='grid'>";

    auto esc = [](const std::string &s)->std::string {
        std::string out;
        for (char c : s) {
            switch (c) {
                case '&': out += "&amp;"; break;
                case '<': out += "&lt;"; break;
                case '>': out += "&gt;"; break;
                case '"': out += "&quot;"; break;
                case '\'': out += "&#39;"; break;
                default: out += c;
            }
        }
        return out;
    };

    for (const auto &c : all) {
        html << "<div class='card'>"
             << "<div class='name'>" << esc(c.getName()) << "</div>"
             << "<div class='meta'><strong>Phone:</strong> " << esc(c.getPhone()) << "</div>"
             << "<div class='meta'><strong>Email:</strong> " << esc(c.getEmail()) << "</div>"
             << "<div class='small'>ID: " << c.getId() << "</div>"
             << "<div class='actions'>"
             << "<button class='btn btn-edit' onclick=\"location.href='/contacts/html'\">Refresh</button>"
             << "<button class='btn btn-del' onclick=\"fetch('/contacts/" << c.getId() << "',{method:'DELETE'}).then(()=>location.reload())\">Delete</button>"
             << "</div>"
             << "</div>";
    }

    html << "</div></div></body></html>";

    res.set_content(html.str(), "text/html");
});





    // Serve the full web UI at the root path "/"
svr.Get("/", [&](const Request& req, Response& res){
    res.set_header("Content-Type", "text/html; charset=utf-8");
    // HTML UI embedded as a raw string literal. It calls the same /contacts API routes.
    const std::string page = R"HTML(
<!doctype html>
<html lang="en">
<head>
  <meta charset="utf-8" />
  <title>Contact Manager (Web UI)</title>
  <meta name="viewport" content="width=device-width,initial-scale=1" />
  <style>
    body{font-family:Arial,Helvetica,sans-serif;background:#f4f6f8;margin:0;padding:20px}
    .card{max-width:960px;margin:0 auto;background:#fff;padding:18px;border-radius:10px;box-shadow:0 6px 20px rgba(0,0,0,0.06)}
    h1{margin:0 0 8px;font-size:22px}
    form{display:flex;gap:8px;flex-wrap:wrap;margin-bottom:12px}
    input{padding:8px;border-radius:6px;border:1px solid #ccd;padding-left:10px;font-size:14px}
    button{padding:9px 12px;border-radius:6px;border:0;cursor:pointer}
    .btn-primary{background:#0b74ff;color:#fff}
    .btn-muted{background:#e9eef8;color:#222}
    .actions{display:flex;gap:8px;align-items:center;justify-content:space-between;margin-bottom:8px}
    table{width:100%;border-collapse:collapse;margin-top:8px}
    th,td{padding:10px;border-bottom:1px solid #eef; text-align:left;font-size:14px}
    thead th{background:#0b74ff;color:#fff;border-bottom:none}
    .small{font-size:13px;color:#666}
    .btn-edit{background:#5cb85c;color:#fff;padding:6px 8px;border-radius:6px}
    .btn-del{background:#ff5c5c;color:#fff;padding:6px 8px;border-radius:6px}
    @media(max-width:700px){form{flex-direction:column}}
  </style>
</head>
<body>
  <div class="card">
    <h1>Contact Manager (Web UI)</h1>
    <p class="small">Web UI served by the C++ backend.</p>

    <form id="contactForm">
      <input id="name" placeholder="Name" required />
      <input id="phone" placeholder="Phone" required />
      <input id="email" placeholder="Email" required />
      <button class="btn-primary" id="submitBtn" type="submit">Add Contact</button>
      <button type="button" class="btn-muted" id="clearBtn">Clear</button>
    </form>

    <div class="actions">
      <div><input id="search" placeholder="Search by name or phone" /></div>
      <div><button id="refreshBtn" class="btn-muted">Refresh</button></div>
    </div>

    <table>
      <thead>
        <tr><th style="width:60px">ID</th><th>Name</th><th>Phone</th><th>Email</th><th style="width:170px">Actions</th></tr>
      </thead>
      <tbody id="tbody"></tbody>
    </table>

    <p class="small" id="status" style="margin-top:10px;color:#666">Status: idle</p>
  </div>

<script>
const API_ROOT = ''; // relative paths since UI is served from same origin

const form = document.getElementById('contactForm');
const nameIn = document.getElementById('name');
const phoneIn = document.getElementById('phone');
const emailIn = document.getElementById('email');
const tbody = document.getElementById('tbody');
const status = document.getElementById('status');
const search = document.getElementById('search');
const refreshBtn = document.getElementById('refreshBtn');
const clearBtn = document.getElementById('clearBtn');

let editId = null;

function setStatus(msg, err=false){
  status.textContent = 'Status: ' + msg;
  status.style.color = err ? '#c94444' : '#666';
}

async function loadContacts(query=''){
  try{
    setStatus('loading contacts...');
    const url = query ? `/contacts/search?q=${encodeURIComponent(query)}` : `/contacts`;
    const res = await fetch(url);
    if(!res.ok) throw new Error('Failed to load');
    const data = await res.json();
    renderTable(data);
    setStatus('loaded ' + data.length + ' contacts');
  }catch(e){
    setStatus('error loading contacts: '+e.message, true);
    console.error(e);
  }
}

function renderTable(list){
  tbody.innerHTML = '';
  if(!list || list.length === 0){
    const tr = document.createElement('tr');
    tr.innerHTML = '<td colspan="5" style="text-align:center;color:#666">No contacts yet</td>';
    tbody.appendChild(tr);
    return;
  }
  list.forEach(c=>{
    const tr = document.createElement('tr');
    tr.innerHTML = `
      <td>${c.id}</td>
      <td>${escapeHtml(c.name)}</td>
      <td>${escapeHtml(c.phone)}</td>
      <td>${escapeHtml(c.email)}</td>
      <td>
        <button class="btn-edit" data-id="${c.id}">Edit</button>
        <button class="btn-del" data-id="${c.id}">Delete</button>
      </td>
    `;
    tbody.appendChild(tr);
  });
}

function escapeHtml(s){ return (s+'').replace(/[&<>"']/g, ch => ({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[ch])); }

form.addEventListener('submit', async e=>{
  e.preventDefault();
  const name = nameIn.value.trim(), phone = phoneIn.value.trim(), email = emailIn.value.trim();
  if(!name||!phone||!email){ alert('Fill all fields'); return; }
  try{
    setStatus(editId? 'updating...' : 'adding...');
    if(editId===null){
      const res = await fetch(`/contacts`, {
        method:'POST', headers:{'Content-Type':'application/json'},
        body: JSON.stringify({name,phone,email})
      });
      if(!res.ok) throw new Error('Add failed');
      await res.json();
    } else {
      const res = await fetch(`/contacts/${editId}`, {
        method:'PUT', headers:{'Content-Type':'application/json'},
        body: JSON.stringify({name,phone,email})
      });
      if(!res.ok) throw new Error('Update failed');
      editId = null;
      submitBtn.textContent = 'Add Contact';
    }
    form.reset();
    await loadContacts(search.value.trim());
  }catch(err){
    console.error(err);
    setStatus('error: '+err.message, true);
    alert('Error: ' + err.message);
  }
});

tbody.addEventListener('click', async (ev)=>{
  const t = ev.target;
  if(t.matches('.btn-del')){
    const id = t.dataset.id;
    if(!confirm('Delete contact #'+id+'?')) return;
    try{
      setStatus('deleting...');
      const res = await fetch(`/contacts/${id}`, { method: 'DELETE' });
      if(!res.ok) throw new Error('Delete failed');
      await loadContacts(search.value.trim());
    }catch(err){
      setStatus('error: '+err.message, true);
      alert('Delete failed');
    }
  } else if(t.matches('.btn-edit')){
    const id = t.dataset.id;
    const row = t.closest('tr');
    nameIn.value = row.children[1].textContent;
    phoneIn.value = row.children[2].textContent;
    emailIn.value = row.children[3].textContent;
    editId = id;
    submitBtn.textContent = 'Update Contact';
    setStatus('editing id '+id);
  }
});

refreshBtn.addEventListener('click', ()=> loadContacts(search.value.trim()));
clearBtn.addEventListener('click', ()=> { form.reset(); editId=null; submitBtn.textContent='Add Contact'; setStatus('idle'); });

search.addEventListener('input', ()=> {
  clearTimeout(search._timer);
  search._timer = setTimeout(()=> loadContacts(search.value.trim()), 250);
});

window.addEventListener('load', ()=> loadContacts());
</script>
</body>
</html>
)HTML";

    res.set_content(page, "text/html");
});



    cout << "C++ server running at http://localhost:8080\n";
    svr.listen("0.0.0.0", 8080);
    return 0;
}
